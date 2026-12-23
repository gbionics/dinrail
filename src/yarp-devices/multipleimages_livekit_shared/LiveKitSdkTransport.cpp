// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "LiveKitTransport.h"

#include <livekit/livekit.h>

#include <yarp/os/LogComponent.h>
#include <yarp/os/LogStream.h>

#include <algorithm>
#include <charconv>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

namespace dinrail::livekit_transport
{

namespace
{

YARP_LOG_COMPONENT(LIVEKIT_TRANSPORT, "dinrail.devices.multipleimages_livekit.transport")

class SdkLease
{
public:
    SdkLease()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_users == 0)
        {
            s_ownsInitialization = livekit::initialize(livekit::LogLevel::Warn);
        }
        ++s_users;
    }

    SdkLease(const SdkLease&) = delete;
    SdkLease& operator=(const SdkLease&) = delete;

    ~SdkLease()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (--s_users == 0 && s_ownsInitialization)
        {
            livekit::shutdown();
        }
    }

private:
    static inline std::mutex s_mutex;
    static inline std::size_t s_users{0};
    static inline bool s_ownsInitialization{false};
};

std::optional<livekit::VideoCodec> toSdkCodec(VideoCodec codec)
{
    switch (codec)
    {
    case VideoCodec::VP8:
        return livekit::VideoCodec::VP8;
    case VideoCodec::VP9:
        return livekit::VideoCodec::VP9;
    case VideoCodec::H264:
        return livekit::VideoCodec::H264;
    case VideoCodec::H265:
        return livekit::VideoCodec::H265;
    case VideoCodec::AV1:
        return livekit::VideoCodec::AV1;
    case VideoCodec::Default:
        break;
    }
    return std::nullopt;
}

// Attribute of a byte stream with the time of the message
constexpr const char* kTimestampAttribute = "ts";

class SdkVideoTrackPublisher final : public IVideoTrackPublisher
{
public:
    SdkVideoTrackPublisher(std::shared_ptr<SdkLease> sdk,
                           std::shared_ptr<livekit::VideoSource> source,
                           std::shared_ptr<livekit::LocalVideoTrack> track,
                           std::weak_ptr<livekit::LocalParticipant> participant)
        : m_sdk(std::move(sdk))
        , m_source(std::move(source))
        , m_track(std::move(track))
        , m_participant(std::move(participant))
        , m_sid(m_track->sid())
    {
    }

    ~SdkVideoTrackPublisher() override
    {
        if (auto participant = m_participant.lock())
        {
            try
            {
                participant->unpublishTrack(m_sid);
            } catch (const std::exception& e)
            {
                yCWarning(LIVEKIT_TRANSPORT) << "Failed to unpublish video track:" << e.what();
            }
        }
    }

    bool pushFrame(const std::uint8_t* rgba,
                   int width,
                   int height,
                   const FrameMetadata& metadata) override
    {
        if (width != m_source->width() || height != m_source->height())
        {
            return false;
        }
        try
        {
            const std::size_t size = static_cast<std::size_t>(width) * height * 4;
            livekit::VideoFrame frame(width,
                                      height,
                                      livekit::VideoBufferType::RGBA,
                                      std::vector<std::uint8_t>(rgba, rgba + size));
            livekit::VideoCaptureOptions options;
            options.metadata
                = livekit::VideoFrameMetadata{metadata.timeUs,
                                              static_cast<std::uint32_t>(metadata.sequenceNumber),
                                              std::nullopt};
            m_source->captureFrame(frame, options);
        } catch (const std::exception& e)
        {
            yCWarning(LIVEKIT_TRANSPORT) << "Failed to push video frame:" << e.what();
            return false;
        }
        return true;
    }

    bool pushI420(const std::uint8_t* y,
                  const std::uint8_t* u,
                  const std::uint8_t* v,
                  int width,
                  int height,
                  const FrameMetadata& metadata) override
    {
        if (width != m_source->width() || height != m_source->height())
        {
            return false;
        }
        try
        {
            const std::size_t lumaSize = static_cast<std::size_t>(width) * height;
            const std::size_t chromaSize
                = static_cast<std::size_t>((width + 1) / 2) * ((height + 1) / 2);
            std::vector<std::uint8_t> data;
            data.reserve(lumaSize + 2 * chromaSize);
            data.insert(data.end(), y, y + lumaSize);
            data.insert(data.end(), u, u + chromaSize);
            data.insert(data.end(), v, v + chromaSize);
            livekit::VideoFrame frame(width,
                                      height,
                                      livekit::VideoBufferType::I420,
                                      std::move(data));
            livekit::VideoCaptureOptions options;
            options.metadata
                = livekit::VideoFrameMetadata{metadata.timeUs,
                                              static_cast<std::uint32_t>(metadata.sequenceNumber),
                                              std::nullopt};
            m_source->captureFrame(frame, options);
        } catch (const std::exception& e)
        {
            yCWarning(LIVEKIT_TRANSPORT) << "Failed to push video frame:" << e.what();
            return false;
        }
        return true;
    }

private:
    std::shared_ptr<SdkLease> m_sdk;
    std::shared_ptr<livekit::VideoSource> m_source;
    std::shared_ptr<livekit::LocalVideoTrack> m_track;
    std::weak_ptr<livekit::LocalParticipant> m_participant;
    std::string m_sid;
};

// The messages of a depth track are sent to a client as byte streams: unlike the data tracks of
// LiveKit, which are lossy and in the tests carried at most 1 to 1.5 MB/s, they are reliable and
// they reached 8 to 9 MB/s. Each message is a stream, as a stream is delivered completely or not
// at all. Several threads send them, as the streams are slow to open one after the other.
class SdkByteStreamPublisher final : public IDataTrackPublisher
{
public:
    // The messages that wait for a thread, and that are not sent yet, beyond which new ones are
    // dropped: the receiver is not keeping up, and old images are no use
    static constexpr std::size_t kMaxWaiting = 2;
    static constexpr int kThreads = 4;

    SdkByteStreamPublisher(std::shared_ptr<SdkLease> sdk,
                           std::shared_ptr<livekit::LocalParticipant> participant,
                           std::string topic,
                           std::string destination)
        : m_sdk(std::move(sdk))
        , m_participant(std::move(participant))
        , m_topic(std::move(topic))
        , m_destination(std::move(destination))
    {
        for (int i = 0; i < kThreads; ++i)
        {
            m_workers.emplace_back([this] { run(); });
        }
    }

    ~SdkByteStreamPublisher() override
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stop = true;
        }
        m_condition.notify_all();
        for (std::thread& worker : m_workers)
        {
            worker.join();
        }
    }

    bool push(std::vector<std::uint8_t>&& payload, std::uint64_t userTimestampUs) override
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_queue.size() >= kMaxWaiting)
            {
                return false;
            }
            m_queue.emplace_back(std::move(payload), userTimestampUs);
        }
        m_condition.notify_one();
        return true;
    }

private:
    void run()
    {
        while (true)
        {
            std::pair<std::vector<std::uint8_t>, std::uint64_t> message;
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                m_condition.wait(lock, [this] { return m_stop || !m_queue.empty(); });
                if (m_stop)
                {
                    return;
                }
                message = std::move(m_queue.front());
                m_queue.pop_front();
            }
            try
            {
                livekit::SendByteOptions options;
                options.attributes.emplace(kTimestampAttribute, std::to_string(message.second));
                options.destination_identities = {m_destination};
                options.name = m_topic;
                options.compress = false; // The depth payload is already compressed.
                m_participant->sendBytes(message.first, m_topic, options);
            } catch (const std::exception& e)
            {
                yCWarning(LIVEKIT_TRANSPORT)
                    << "Failed to send a message of" << m_topic << ":" << e.what();
            }
        }
    }

    std::shared_ptr<SdkLease> m_sdk;
    std::shared_ptr<livekit::LocalParticipant> m_participant;
    std::string m_topic;
    std::string m_destination;
    std::mutex m_mutex;
    std::condition_variable m_condition;
    std::deque<std::pair<std::vector<std::uint8_t>, std::uint64_t>> m_queue;
    bool m_stop{false};
    std::vector<std::thread> m_workers;
};
// Reads the byte streams of a topic in a thread of its own, as the handlers of the SDK must not
// block
class StreamWorker
{
public:
    StreamWorker(std::string publisherIdentity, DataFrameHandler handler)
        : m_publisher(std::move(publisherIdentity))
        , m_handler(std::move(handler))
        , m_thread([this] { run(); })
    {
    }

    ~StreamWorker()
    {
        stop();
    }

    void add(std::shared_ptr<livekit::ByteStreamReader> reader, const std::string& sender)
    {
        if (sender != m_publisher)
        {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stop)
            {
                return;
            }
            m_queue.push_back(std::move(reader));
        }
        m_condition.notify_one();
    }

    void stop()
    {
        std::shared_ptr<livekit::ByteStreamReader> reader;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stop = true;
            reader = m_activeReader;
        }
        if (reader)
        {
            reader->close();
        }
        m_condition.notify_all();
        if (m_thread.joinable() && m_thread.get_id() != std::this_thread::get_id())
        {
            m_thread.join();
        }
    }

private:
    void run()
    {
        while (true)
        {
            std::shared_ptr<livekit::ByteStreamReader> reader;
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                m_condition.wait(lock, [this] { return m_stop || !m_queue.empty(); });
                if (m_stop)
                {
                    return;
                }
                reader = std::move(m_queue.front());
                m_queue.pop_front();
                m_activeReader = reader;
            }
            try
            {
                const auto payload = reader->readAll();
                {
                    std::lock_guard<std::mutex> lock(m_mutex);
                    if (m_stop)
                    {
                        return;
                    }
                }
                std::optional<std::uint64_t> timestamp;
                const auto& attributes = reader->info().attributes;
                if (const auto attribute = attributes.find(kTimestampAttribute);
                    attribute != attributes.end())
                {
                    const std::string& value = attribute->second;
                    const char* end = value.data() + value.size();
                    std::uint64_t parsed;
                    const auto [ptr, error] = std::from_chars(value.data(), end, parsed);
                    if (error != std::errc{} || ptr != end)
                    {
                        throw std::invalid_argument("Invalid byte stream timestamp");
                    }
                    timestamp = parsed;
                }
                m_handler(payload, timestamp);
            } catch (const std::exception& e)
            {
                yCWarning(LIVEKIT_TRANSPORT)
                    << "Discarded a byte stream from" << m_publisher << ":" << e.what();
            }
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_activeReader.reset();
            }
        }
    }

    std::string m_publisher;
    DataFrameHandler m_handler;
    std::mutex m_mutex;
    std::condition_variable m_condition;
    std::deque<std::shared_ptr<livekit::ByteStreamReader>> m_queue;
    std::shared_ptr<livekit::ByteStreamReader> m_activeReader;
    bool m_stop{false};
    std::thread m_thread;
};

class SdkRoom final : public IRoom, private livekit::RoomDelegate
{
public:
    ~SdkRoom() override
    {
        disconnect();
    }

    bool connect(const std::string& url, const std::string& token, RoomEvents events) override
    {
        disconnect();
        try
        {
            auto sdk = std::make_shared<SdkLease>();
            {
                std::lock_guard<std::mutex> lock(m_eventsMutex);
                m_events = std::move(events);
            }
            auto room = std::make_unique<livekit::Room>();
            room->setDelegate(this);

            livekit::RoomOptions options;
            options.adaptive_stream = false;
            // Only the tracks requested with subscribeVideo() are subscribed, see
            // onTrackPublished()
            options.auto_subscribe = false;
            if (!room->connect(url, token, options))
            {
                return false;
            }
            m_room = std::move(room);
            m_sdk = std::move(sdk);
            return true;
        } catch (const std::exception& e)
        {
            yCError(LIVEKIT_TRANSPORT) << "Failed to connect to" << url << ":" << e.what();
            return false;
        }
    }

    void disconnect() override
    {
        if (!m_room)
        {
            return;
        }
        unsubscribeAll();
        try
        {
            m_room->disconnect();
        } catch (const std::exception& e)
        {
            yCWarning(LIVEKIT_TRANSPORT) << "Failed to disconnect:" << e.what();
        }
        m_room.reset();
        m_sdk.reset();
    }

    std::string roomName() const override
    {
        return m_room ? m_room->roomInfo().name : std::string{};
    }

    std::string localIdentity() const override
    {
        const auto participant = localParticipant();
        return participant ? participant->identity() : std::string{};
    }

    std::unique_ptr<IVideoTrackPublisher> publishVideoTrack(const std::string& name,
                                                            int width,
                                                            int height,
                                                            double maxFramerate,
                                                            int maxBitrateKbps,
                                                            VideoCodec codec) override
    {
        const auto participant = localParticipant();
        if (!participant)
        {
            return nullptr;
        }
        try
        {
            auto source = std::make_shared<livekit::VideoSource>(width, height);
            auto track = livekit::LocalVideoTrack::createLocalVideoTrack(name, source);

            livekit::TrackPublishOptions options;
            options.source = livekit::TrackSource::SOURCE_CAMERA;
            options.simulcast = false;
            options.video_encoding = livekit::VideoEncodingOptions{};
            options.video_encoding->max_framerate = maxFramerate;
            if (maxBitrateKbps > 0)
            {
                options.video_encoding->max_bitrate = std::uint64_t{1000} * maxBitrateKbps;
            }
            if (const auto sdkCodec = toSdkCodec(codec))
            {
                options.video_codec = *sdkCodec;
            }
            options.frame_metadata_features = livekit::FrameMetadataFeatures{true, true, false};
            // The clients expect the requested size: the encoder must not lower the resolution
            // when the bandwidth estimation is still low.
            options.degradation_preference = livekit::DegradationPreference::MaintainResolution;
            participant->publishTrack(track, options);
            return std::make_unique<SdkVideoTrackPublisher>(m_sdk,
                                                            std::move(source),
                                                            std::move(track),
                                                            participant);
        } catch (const std::exception& e)
        {
            yCError(LIVEKIT_TRANSPORT)
                << "Failed to publish video track" << name << ":" << e.what();
            return nullptr;
        }
    }

    std::unique_ptr<IDataTrackPublisher>
    publishDataTrack(const std::string& name, const std::string& destinationIdentity) override
    {
        const auto participant = localParticipant();
        if (!participant)
        {
            return nullptr;
        }
        return std::make_unique<SdkByteStreamPublisher>(m_sdk,
                                                        participant,
                                                        name,
                                                        destinationIdentity);
    }
    void registerRpcHandler(const std::string& method, RpcHandler handler) override
    {
        const auto participant = localParticipant();
        if (!participant)
        {
            return;
        }
        participant->registerRpcMethod(method,
                                       [handler = std::move(handler)](
                                           const livekit::RpcInvocationData& data)
                                           -> std::optional<std::string> {
                                           try
                                           {
                                               return handler(data.caller_identity, data.payload);
                                           } catch (const std::exception& e)
                                           {
                                               throw livekit::RpcError(livekit::RpcError::ErrorCode::
                                                                           APPLICATION_ERROR,
                                                                       e.what());
                                           }
                                       });
    }

    bool performRpc(const std::string& destinationIdentity,
                    const std::string& method,
                    const std::string& payload,
                    std::chrono::milliseconds timeout,
                    std::string& response) override
    {
        const auto participant = localParticipant();
        if (!participant)
        {
            return false;
        }
        try
        {
            response = participant->performRpc(destinationIdentity,
                                               method,
                                               payload,
                                               std::chrono::duration<double>(timeout).count());
            return true;
        } catch (const std::exception& e)
        {
            yCError(LIVEKIT_TRANSPORT)
                << "RPC" << method << "to" << destinationIdentity << "failed:" << e.what();
            return false;
        }
    }

    void subscribeVideo(const std::string& publisherIdentity,
                        const std::string& trackName,
                        VideoFrameHandler handler) override
    {
        subscribeFrames(publisherIdentity,
                        trackName,
                        livekit::VideoBufferType::RGBA,
                        [handler
                         = std::move(handler)](const livekit::VideoFrame& frame,
                                               const std::optional<FrameMetadata>& metadata) {
                            if (frame.type() == livekit::VideoBufferType::RGBA)
                            {
                                handler(frame.data(), frame.width(), frame.height(), metadata);
                            } else
                            {
                                const livekit::VideoFrame rgba
                                    = frame.convert(livekit::VideoBufferType::RGBA);
                                handler(rgba.data(), rgba.width(), rgba.height(), metadata);
                            }
                        });
    }

    void subscribeI420(const std::string& publisherIdentity,
                       const std::string& trackName,
                       I420FrameHandler handler) override
    {
        subscribeFrames(publisherIdentity,
                        trackName,
                        livekit::VideoBufferType::I420,
                        [handler
                         = std::move(handler)](const livekit::VideoFrame& frame,
                                               const std::optional<FrameMetadata>& metadata) {
                            const auto deliver = [&](const livekit::VideoFrame& i420) {
                                const auto planes = i420.planeInfos();
                                if (planes.size() != 3)
                                {
                                    return;
                                }
                                I420Frame view;
                                view.y = reinterpret_cast<const std::uint8_t*>(planes[0].data_ptr);
                                view.u = reinterpret_cast<const std::uint8_t*>(planes[1].data_ptr);
                                view.v = reinterpret_cast<const std::uint8_t*>(planes[2].data_ptr);
                                view.yStride = static_cast<int>(planes[0].stride);
                                view.uvStride = static_cast<int>(planes[1].stride);
                                view.width = i420.width();
                                view.height = i420.height();
                                handler(view, metadata);
                            };
                            if (frame.type() == livekit::VideoBufferType::I420)
                            {
                                deliver(frame);
                            } else
                            {
                                deliver(frame.convert(livekit::VideoBufferType::I420));
                            }
                        });
    }

    void subscribeFrames(
        const std::string& publisherIdentity,
        const std::string& trackName,
        livekit::VideoBufferType format,
        std::function<void(const livekit::VideoFrame&, const std::optional<FrameMetadata>&)> handler)
    {
        if (!m_room)
        {
            return;
        }
        livekit::VideoStream::Options options;
        options.capacity = 2;
        options.format = format;
        m_room->setOnVideoFrameEventCallback(
            publisherIdentity,
            trackName,
            [handler = std::move(handler)](const livekit::VideoFrameEvent& event) {
                std::optional<FrameMetadata> metadata;
                if (event.metadata && event.metadata->frame_id && event.metadata->user_timestamp_us)
                {
                    metadata = FrameMetadata{static_cast<std::int32_t>(*event.metadata->frame_id),
                                             *event.metadata->user_timestamp_us};
                }
                handler(event.frame, metadata);
            },
            options);
        {
            std::lock_guard<std::mutex> lock(m_subscriptionsMutex);
            m_videoSubscriptions.emplace_back(publisherIdentity, trackName);
        }

        // The track can already be published, otherwise onTrackPublished() subscribes to it.
        if (const auto publisher = m_room->remoteParticipant(publisherIdentity).lock())
        {
            for (const auto& [sid, publication] : publisher->trackPublications())
            {
                subscribeIfWanted(publisherIdentity, publication);
            }
        }
    }

    void subscribeData(const std::string& publisherIdentity,
                       const std::string& trackName,
                       DataFrameHandler handler) override
    {
        if (!m_room)
        {
            return;
        }
        auto worker = std::make_shared<StreamWorker>(publisherIdentity, std::move(handler));
        try
        {
            m_room->registerByteStreamHandler(trackName,
                                              [worker](std::shared_ptr<livekit::ByteStreamReader>
                                                           reader,
                                                       const std::string& sender) {
                                                  worker->add(std::move(reader), sender);
                                              });
        } catch (const std::exception& e)
        {
            yCError(LIVEKIT_TRANSPORT) << "Failed to subscribe to" << trackName << ":" << e.what();
            return;
        }
        m_streamWorkers.emplace_back(trackName, std::move(worker));
    }
    void unsubscribeAll() override
    {
        if (!m_room)
        {
            return;
        }
        std::vector<std::pair<std::string, std::string>> videoSubscriptions;
        {
            std::lock_guard<std::mutex> lock(m_subscriptionsMutex);
            videoSubscriptions.swap(m_videoSubscriptions);
        }
        for (const auto& [identity, name] : videoSubscriptions)
        {
            m_room->clearOnVideoFrameCallback(identity, name);
        }
        for (const auto& [topic, worker] : m_streamWorkers)
        {
            m_room->unregisterByteStreamHandler(topic);
            worker->stop();
        }
        m_streamWorkers.clear();
    }

private:
    std::shared_ptr<livekit::LocalParticipant> localParticipant() const
    {
        return m_room ? m_room->localParticipant().lock() : nullptr;
    }

    RoomEvents events() const
    {
        std::lock_guard<std::mutex> lock(m_eventsMutex);
        return m_events;
    }

    void subscribeIfWanted(const std::string& publisherIdentity,
                           const std::shared_ptr<livekit::RemoteTrackPublication>& publication)
    {
        if (!publication || publication->kind() != livekit::TrackKind::KIND_VIDEO)
        {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(m_subscriptionsMutex);
            if (std::find(m_videoSubscriptions.begin(),
                          m_videoSubscriptions.end(),
                          std::make_pair(publisherIdentity, publication->name()))
                == m_videoSubscriptions.end())
            {
                return;
            }
        }
        publication->setSubscribed(true);
    }

    // livekit::RoomDelegate
    void onTrackPublished(livekit::Room&, const livekit::TrackPublishedEvent& event) override
    {
        // The event does not always carry the publication, so check all the ones of the
        // participant.
        if (event.participant)
        {
            for (const auto& [sid, publication] : event.participant->trackPublications())
            {
                subscribeIfWanted(event.participant->identity(), publication);
            }
        }
    }

    void
    onParticipantConnected(livekit::Room&, const livekit::ParticipantConnectedEvent& event) override
    {
        if (const auto callback = events().participantConnected; callback && event.participant)
        {
            callback(event.participant->identity());
        }
    }

    void onParticipantDisconnected(livekit::Room&,
                                   const livekit::ParticipantDisconnectedEvent& event) override
    {
        if (const auto callback = events().participantDisconnected; callback && event.participant)
        {
            callback(event.participant->identity());
        }
    }

    void onReconnected(livekit::Room&, const livekit::ReconnectedEvent&) override
    {
        if (const auto callback = events().reconnected)
        {
            callback();
        }
    }

    void onDisconnected(livekit::Room&, const livekit::DisconnectedEvent&) override
    {
        if (const auto callback = events().disconnected)
        {
            callback();
        }
    }

    std::shared_ptr<SdkLease> m_sdk;
    std::unique_ptr<livekit::Room> m_room;
    std::vector<std::pair<std::string, std::string>> m_videoSubscriptions;
    std::vector<std::pair<std::string, std::shared_ptr<StreamWorker>>> m_streamWorkers;
    mutable std::mutex m_subscriptionsMutex;
    mutable std::mutex m_eventsMutex;
    RoomEvents m_events;
};

} // namespace

std::unique_ptr<IRoom> createSdkRoom()
{
    return std::make_unique<SdkRoom>();
}

} // namespace dinrail::livekit_transport
