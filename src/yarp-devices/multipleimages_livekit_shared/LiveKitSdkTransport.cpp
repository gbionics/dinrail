// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "LiveKitTransport.h"

#include <livekit/livekit.h>

#include <yarp/os/LogComponent.h>
#include <yarp/os/LogStream.h>

#include <algorithm>
#include <exception>
#include <mutex>
#include <utility>

namespace dinrail::livekit_transport
{

namespace
{

YARP_LOG_COMPONENT(LIVEKIT_TRANSPORT, "dinrail.devices.multipleimages_livekit.transport")

void initializeSdk()
{
    static const bool initialized = livekit::initialize(livekit::LogLevel::Warn);
    (void)initialized;
}

class SdkVideoTrackPublisher final : public IVideoTrackPublisher
{
public:
    SdkVideoTrackPublisher(std::shared_ptr<livekit::VideoSource> source,
                           std::shared_ptr<livekit::LocalVideoTrack> track,
                           std::weak_ptr<livekit::LocalParticipant> participant)
        : m_source(std::move(source))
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

private:
    std::shared_ptr<livekit::VideoSource> m_source;
    std::shared_ptr<livekit::LocalVideoTrack> m_track;
    std::weak_ptr<livekit::LocalParticipant> m_participant;
    std::string m_sid;
};

class SdkDataTrackPublisher final : public IDataTrackPublisher
{
public:
    explicit SdkDataTrackPublisher(std::shared_ptr<livekit::LocalDataTrack> track)
        : m_track(std::move(track))
    {
    }

    ~SdkDataTrackPublisher() override
    {
        try
        {
            m_track->unpublishDataTrack();
        } catch (const std::exception& e)
        {
            yCWarning(LIVEKIT_TRANSPORT) << "Failed to unpublish data track:" << e.what();
        }
    }

    bool push(std::vector<std::uint8_t>&& payload, std::uint64_t userTimestampUs) override
    {
        return m_track->tryPush(std::move(payload), userTimestampUs).ok();
    }

private:
    std::shared_ptr<livekit::LocalDataTrack> m_track;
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
            initializeSdk();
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

    std::unique_ptr<IVideoTrackPublisher>
    publishVideoTrack(const std::string& name, int width, int height, double maxFramerate) override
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
            options.frame_metadata_features = livekit::FrameMetadataFeatures{true, true, false};
            // The clients expect the requested size: the encoder must not lower the resolution
            // when the bandwidth estimation is still low.
            options.degradation_preference = livekit::DegradationPreference::MaintainResolution;
            participant->publishTrack(track, options);
            return std::make_unique<SdkVideoTrackPublisher>(std::move(source),
                                                            std::move(track),
                                                            participant);
        } catch (const std::exception& e)
        {
            yCError(LIVEKIT_TRANSPORT)
                << "Failed to publish video track" << name << ":" << e.what();
            return nullptr;
        }
    }

    std::unique_ptr<IDataTrackPublisher> publishDataTrack(const std::string& name) override
    {
        const auto participant = localParticipant();
        if (!participant)
        {
            return nullptr;
        }
        try
        {
            auto result = participant->publishDataTrack(name);
            if (!result.ok())
            {
                yCError(LIVEKIT_TRANSPORT)
                    << "Failed to publish data track" << name << ":" << result.error().message;
                return nullptr;
            }
            return std::make_unique<SdkDataTrackPublisher>(std::move(result).value());
        } catch (const std::exception& e)
        {
            yCError(LIVEKIT_TRANSPORT) << "Failed to publish data track" << name << ":" << e.what();
            return nullptr;
        }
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
        if (!m_room)
        {
            return;
        }
        livekit::VideoStream::Options options;
        options.capacity = 2;
        options.format = livekit::VideoBufferType::RGBA;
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
                if (event.frame.type() == livekit::VideoBufferType::RGBA)
                {
                    handler(event.frame.data(), event.frame.width(), event.frame.height(), metadata);
                } else
                {
                    const livekit::VideoFrame rgba
                        = event.frame.convert(livekit::VideoBufferType::RGBA);
                    handler(rgba.data(), rgba.width(), rgba.height(), metadata);
                }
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
        m_dataSubscriptions.push_back(
            m_room->addOnDataFrameCallback(publisherIdentity,
                                           trackName,
                                           [handler = std::move(
                                                handler)](const std::vector<std::uint8_t>& payload,
                                                          std::optional<std::uint64_t> timestamp) {
                                               handler(payload, timestamp);
                                           }));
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
        for (const livekit::DataFrameCallbackId id : m_dataSubscriptions)
        {
            m_room->removeOnDataFrameCallback(id);
        }
        m_dataSubscriptions.clear();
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

    std::unique_ptr<livekit::Room> m_room;
    std::vector<std::pair<std::string, std::string>> m_videoSubscriptions;
    std::vector<livekit::DataFrameCallbackId> m_dataSubscriptions;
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
