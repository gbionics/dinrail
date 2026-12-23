// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "DinRailMultipleImagesNWSLiveKit.h"

#include "MultipleImagesLiveKitProtocol.h"
#include "PreciseSleep.h"

#include "LiveKitToken.h"

#include <yarp/dev/PolyDriver.h>
#include <yarp/os/LogComponent.h>
#include <yarp/os/LogStream.h>

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <atomic>
#include <numeric>

namespace
{
YARP_LOG_COMPONENT(MULTIPLEIMAGES_NWS, "dinrail.devices.dr_multipleimages_nws_livekit")

using namespace dinrail::livekit_transport;
using namespace dinrail::multipleimages_livekit;

// Bits per pixel of the bitrate of a depth image packed in a video, if it is not set
constexpr double kPackedBitsPerPixel = 0.35;
// A lossless depth image is sent as a single message, as the byte streams are reliable: this is
// only a limit for the size of a message, that a compressed image never reaches
constexpr std::size_t kDepthMessageSize = std::size_t{64} << 20;

// Map the depth between min and max (the near values are warm) to colors, with the pixels without a
// measurement in black. The output is a BGR image.
void renderDepth(const cv::Mat& depth, double min, double max, cv::Mat& gray, cv::Mat& color)
{
    const double scale = 255.0 / (max - min);
    depth.convertTo(gray, CV_8U, -scale, 255.0 + min * scale);
    cv::applyColorMap(gray, color, cv::COLORMAP_TURBO);
    color.setTo(cv::Scalar::all(0), depth == 0);
}

std::optional<dinrail::ImageFormat> formatOf(const cv::Mat& image)
{
    for (const dinrail::ImageFormat format :
         {dinrail::ImageFormat::BGR8, dinrail::ImageFormat::BGRA8, dinrail::ImageFormat::DEPTH16})
    {
        if (dinrail::hasImageFormat(image, format))
        {
            return format;
        }
    }
    return std::nullopt;
}

} // namespace

DinRailMultipleImagesNWSLiveKit::DinRailMultipleImagesNWSLiveKit()
    : m_roomFactory(&createSdkRoom)
    , m_clock(&std::chrono::steady_clock::now)
    , m_cycle([this] { run(); })
{
}

DinRailMultipleImagesNWSLiveKit::~DinRailMultipleImagesNWSLiveKit()
{
    close();
}

void DinRailMultipleImagesNWSLiveKit::setRoomFactory(RoomFactory factory)
{
    m_roomFactory = std::move(factory);
}

void DinRailMultipleImagesNWSLiveKit::setClock(
    std::function<std::chrono::steady_clock::time_point()> clock)
{
    m_clock = std::move(clock);
}

void DinRailMultipleImagesNWSLiveKit::setPacedDepth(bool paced)
{
    m_pacedDepth = paced;
}

struct DinRailMultipleImagesNWSLiveKit::DepthChannel
{
    explicit DepthChannel(std::unique_ptr<IDataTrackPublisher> publisher)
        : track(std::move(publisher))
    {
    }

    std::unique_ptr<IDataTrackPublisher> track;
    // Chunks that are waiting to be sent
    std::atomic<int> pending{0};
};

class DinRailMultipleImagesNWSLiveKit::DepthSender
{
public:
    struct Item
    {
        std::weak_ptr<DepthChannel> channel;
        std::vector<std::uint8_t> payload;
        std::uint64_t timeUs{0};
        std::chrono::steady_clock::time_point due;
    };

    DepthSender()
        : m_thread([this] { run(); })
    {
    }

    ~DepthSender()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stop = true;
        }
        m_condition.notify_all();
        m_thread.join();
    }

    void enqueue(std::vector<Item>&& items)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            for (Item& item : items)
            {
                m_queue.push_back(std::move(item));
            }
        }
        m_condition.notify_all();
    }

private:
    void run()
    {
        // The frames are dropped when many of them are sent together, so the pushes are always
        // separated by a minimum time, even if the thread was late.
        constexpr auto kMinGap = std::chrono::milliseconds(1);
        auto lastPush = std::chrono::steady_clock::now();
        std::unique_lock<std::mutex> lock(m_mutex);
        while (!m_stop)
        {
            if (m_queue.empty())
            {
                m_condition.wait(lock);
                continue;
            }
            const auto ready = std::max(m_queue.front().due, lastPush + kMinGap);
            const auto now = std::chrono::steady_clock::now();
            if (now < ready)
            {
                // The wait of the condition variable is coarser than the sleep
                lock.unlock();
                preciseSleep(ready - now);
                lock.lock();
                continue;
            }
            Item item = std::move(m_queue.front());
            m_queue.pop_front();
            lock.unlock();
            // The channel is gone if the client was removed
            if (const auto channel = item.channel.lock())
            {
                channel->track->push(std::move(item.payload), item.timeUs);
                --channel->pending;
            }
            lastPush = std::chrono::steady_clock::now();
            lock.lock();
        }
    }

    std::mutex m_mutex;
    std::condition_variable m_condition;
    std::deque<Item> m_queue;
    bool m_stop{false};
    std::thread m_thread;
};

bool DinRailMultipleImagesNWSLiveKit::open(yarp::os::Searchable& config)
{
    close();
    {
        std::lock_guard<std::mutex> lock(m_jobsMutex);
        m_stopWorker = false;
    }

    const auto connection = dinrail::livekit_token::readConnection(config,
                                                                   "robot",
                                                                   {.canSubscribe = true,
                                                                    .canPublish = true,
                                                                    .canPublishData = true});
    if (!connection)
    {
        return false;
    }
    const std::string& url = connection->url;
    const std::string& token = connection->token;
    const std::string& roomName = connection->roomName;
    const double maxFps = config.check("fps", yarp::os::Value(30.0)).asFloat64();
    if (maxFps <= 0.0)
    {
        yCError(MULTIPLEIMAGES_NWS) << "Parameter 'fps' must be positive, got" << maxFps;
        return false;
    }
    m_period = 1.0 / maxFps;
    const int maxClients = config.check("max_clients", yarp::os::Value(4)).asInt32();
    if (maxClients <= 0)
    {
        yCError(MULTIPLEIMAGES_NWS)
            << "Parameter 'max_clients' must be positive, got" << maxClients;
        return false;
    }
    m_maxClients = static_cast<std::size_t>(maxClients);
    m_packingThreads = config.check("packing_threads", yarp::os::Value(0)).asInt32();
    if (m_packingThreads < 0)
    {
        yCError(MULTIPLEIMAGES_NWS)
            << "Parameter 'packing_threads' cannot be negative, got" << m_packingThreads;
        return false;
    }
    const std::string codecName = config.check("video_codec", yarp::os::Value("")).asString();
    if (!codecName.empty())
    {
        const auto codec = videoCodecFromString(codecName);
        if (!codec)
        {
            yCError(MULTIPLEIMAGES_NWS)
                << "Parameter 'video_codec' must be vp8, vp9, h264, h265 or av1, got" << codecName;
            return false;
        }
        m_videoCodec = *codec;
    }
    m_depthVideoBitrateKbps = config.check("depth_video_bitrate", yarp::os::Value(0)).asInt32();
    if (m_depthVideoBitrateKbps < 0)
    {
        yCError(MULTIPLEIMAGES_NWS)
            << "Parameter 'depth_video_bitrate' cannot be negative, got" << m_depthVideoBitrateKbps;
        return false;
    }
    m_maxTotalPixelRate = config.check("max_total_pixel_rate", yarp::os::Value(0.0)).asFloat64();
    if (m_maxTotalPixelRate < 0.0)
    {
        yCError(MULTIPLEIMAGES_NWS)
            << "Parameter 'max_total_pixel_rate' cannot be negative, got" << m_maxTotalPixelRate;
        return false;
    }

    auto room = m_roomFactory();
    if (!room)
    {
        yCError(MULTIPLEIMAGES_NWS) << "Failed to create the LiveKit room";
        return false;
    }

    RoomEvents events;
    // The events are handled in the worker thread, not to call the SDK from its own handlers.
    events.participantDisconnected = [this](const std::string& identity) {
        enqueueJob([this, identity] { removeClient(identity); });
    };
    events.disconnected = [this] { enqueueJob([this] { removeAllClients(); }); };
    if (!room->connect(url, token, std::move(events)))
    {
        yCError(MULTIPLEIMAGES_NWS) << "Failed to connect to" << url;
        return false;
    }
    if (!roomName.empty() && room->roomName() != roomName)
    {
        yCError(MULTIPLEIMAGES_NWS) << "Connected to the room" << room->roomName()
                                    << "instead of the requested" << roomName;
        room->disconnect();
        return false;
    }

    room->registerRpcHandler(kConfigureMethod,
                             [this](const std::string& caller, const std::string& payload) {
                                 return handleConfigure(caller, payload);
                             });
    room->registerRpcHandler(kGetIntrinsicsMethod,
                             [this](const std::string& caller, const std::string& payload) {
                                 return handleGetIntrinsics(caller, payload);
                             });
    room->registerRpcHandler(kGetFrameNamesMethod,
                             [this](const std::string& caller, const std::string&) {
                                 return handleGetFrameNames(caller);
                             });
    room->registerRpcHandler(kGetExtrinsicsMethod,
                             [this](const std::string& caller, const std::string& payload) {
                                 return handleGetExtrinsics(caller, payload);
                             });

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_room = std::move(room);
        yCInfo(MULTIPLEIMAGES_NWS)
            << "Connected to the room" << m_room->roomName() << "as" << m_room->localIdentity();
    }
    {
        std::lock_guard<std::mutex> lock(m_jobsMutex);
        m_stopWorker = false;
    }
    m_depthSender = std::make_unique<DepthSender>();
    m_worker = std::thread(&DinRailMultipleImagesNWSLiveKit::workerLoop, this);
    return true;
}

bool DinRailMultipleImagesNWSLiveKit::close()
{
    detach();
    stopWorker();
    removeAllClients();
    m_depthSender.reset();

    std::unique_ptr<IRoom> room;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        room = std::move(m_room);
    }
    // The room is disconnected without the lock, as its events and handlers take it.
    if (room)
    {
        room->disconnect();
    }
    return true;
}

bool DinRailMultipleImagesNWSLiveKit::attach(yarp::dev::PolyDriver* poly)
{
    if (poly == nullptr || !poly->isValid())
    {
        yCError(MULTIPLEIMAGES_NWS) << "Invalid device passed to attach";
        return false;
    }

    dinrail::IMultipleImages* sensor = nullptr;
    if (!poly->view(sensor) || sensor == nullptr)
    {
        yCError(MULTIPLEIMAGES_NWS) << "Attached device does not implement "
                                       "dinrail::IMultipleImages";
        return false;
    }

    detach();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_sensor = sensor;
    }

    return start();
}

bool DinRailMultipleImagesNWSLiveKit::start()
{
    return m_cycle.start(std::chrono::duration<double>(m_period));
}

void DinRailMultipleImagesNWSLiveKit::stop()
{
    m_cycle.stop();
}

bool DinRailMultipleImagesNWSLiveKit::isRunning() const
{
    return m_cycle.isRunning();
}
bool DinRailMultipleImagesNWSLiveKit::detach()
{
    if (isRunning())
    {
        stop();
    }
    // The clients cannot be served without the device.
    removeAllClients();
    std::lock_guard<std::mutex> lock(m_mutex);
    m_sensor = nullptr;
    return true;
}

void DinRailMultipleImagesNWSLiveKit::run()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_sensor == nullptr || m_clients.empty())
    {
        return;
    }

    if (!m_sensor->getImages(m_data).ok())
    {
        yCWarning(MULTIPLEIMAGES_NWS, "Failed to get the images from the attached device");
        return;
    }

    const auto now = m_clock();
    sampleUpdates(now);
    for (auto& [identity, client] : m_clients)
    {
        if (client.ready)
        {
            publishToClient(client, now);
        }
    }
}

bool DinRailMultipleImagesNWSLiveKit::layoutMembers(ClientStream& stream)
{
    const cv::Size first = stream.members.front().transform.size();
    const bool sameWidth = std::all_of(stream.members.begin(),
                                       stream.members.end(),
                                       [&](const StreamMember& member) {
                                           return member.transform.size().width == first.width;
                                       });
    const bool sameHeight = std::all_of(stream.members.begin(),
                                        stream.members.end(),
                                        [&](const StreamMember& member) {
                                            return member.transform.size().height == first.height;
                                        });
    if (!sameWidth && !sameHeight)
    {
        return false;
    }

    cv::Point next(0, 0);
    for (StreamMember& member : stream.members)
    {
        member.offset = next;
        const cv::Size size = member.transform.size();
        (sameWidth ? next.y : next.x) += sameWidth ? size.height : size.width;
    }
    stream.size = sameWidth ? cv::Size(first.width, next.y) : cv::Size(next.x, first.height);
    return true;
}

void DinRailMultipleImagesNWSLiveKit::publishToClient(Client& client,
                                                      std::chrono::steady_clock::time_point now)
{
    // A frame is sent also if it is slightly early, to avoid to skip a cycle because of jitter.
    const auto tolerance = std::chrono::round<std::chrono::nanoseconds>(
        std::chrono::duration<double>(m_period / 2.0));

    if (client.nextSend && now + tolerance < *client.nextSend)
    {
        return;
    }
    // Keep the nominal schedule unless at least one full interval was missed.
    if (!client.nextSend || now - *client.nextSend >= client.interval)
    {
        client.nextSend = now;
    }
    *client.nextSend += client.interval;
    for (ClientStream& image : client.streams)
    {
        // The images of a group are sent together, so all of them are needed
        const dinrail::ImageSample* first = nullptr;
        image.resized.create(image.size,
                             image.format == dinrail::ImageFormat::DEPTH16 ? CV_16UC1
                             : image.format == dinrail::ImageFormat::BGRA8 ? CV_8UC4
                                                                           : CV_8UC3);
        bool complete = true;
        for (const StreamMember& member : image.members)
        {
            const auto sample = m_data.images.find(member.name);
            // The images of a group are sent as one, so they must be synchronized with each other
            // already in the device, that is valid, and thus have the same stamp.
            if (sample == m_data.images.end()
                || sample->second.status.state() == dinrail::ImageState::MISSING
                || (!image.group.empty()
                    && sample->second.status.state() != dinrail::ImageState::VALID))
            {
                complete = false;
                break;
            }
            if (!dinrail::hasImageFormat(sample->second.image, image.format))
            {
                yCWarning(MULTIPLEIMAGES_NWS) << "The image" << member.name
                                              << "does not have the size or format that was "
                                                 "requested";
                complete = false;
                break;
            }
            cv::Mat region = image.resized(cv::Rect(member.offset, member.transform.size()));
            if (!member.transform.apply(sample->second.image, region, usesDataTrack(image.format)))
            {
                yCWarning(MULTIPLEIMAGES_NWS) << "The image" << member.name
                                              << "does not have the size or format that was "
                                                 "requested";
                complete = false;
                break;
            }
            first = first != nullptr ? first : &sample->second;
        }
        if (!complete)
        {
            continue;
        }

        // The stamp travels with the image, so they cannot be separated. The images of a group
        // are all valid, so they have the stamp of the device.
        const dinrail::Stamp stamp = first->status ? m_data.stamp : first->stamp;
        if (image.sentAsData())
        {
            // The chunks of an image are spread over the period, so a large image does not make a
            // burst when many are sent together. If the previous image is still being sent, this
            // one is skipped: it is better to have fewer complete images than many incomplete ones.
            if (image.depth->pending > 0)
            {
                continue;
            }
            auto chunks = encodeDepthChunks(stamp, image.resized, kDepthMessageSize);
            if (!m_pacedDepth)
            {
                for (std::vector<std::uint8_t>& chunk : chunks)
                {
                    image.depth->track->push(std::move(chunk), stampTimeUs(stamp));
                }
                continue;
            }
            const auto first = std::chrono::steady_clock::now();
            const auto spacing = client.interval / std::max<std::size_t>(chunks.size(), 1);
            std::vector<DepthSender::Item> items;
            items.reserve(chunks.size());
            for (std::size_t i = 0; i < chunks.size(); ++i)
            {
                items.push_back({image.depth,
                                 std::move(chunks[i]),
                                 stampTimeUs(stamp),
                                 first
                                     + static_cast<std::chrono::steady_clock::duration>(
                                         spacing * static_cast<std::int64_t>(i))});
            }
            image.depth->pending += static_cast<int>(items.size());
            m_depthSender->enqueue(std::move(items));
        } else if (image.packed)
        {
            image.packing->pack(image.resized, image.packY, image.packU, image.packV);
            image.video->pushI420(image.packY.data,
                                  image.packU.data,
                                  image.packV.data,
                                  image.packY.cols,
                                  image.packY.rows,
                                  {stamp.sequenceNumber, stampTimeUs(stamp)});
        } else
        {
            if (image.colormap)
            {
                renderDepth(image.resized, image.rangeMin, image.rangeMax, image.gray, image.color);
            }
            const cv::Mat& color = image.colormap ? image.color : image.resized;
            const bool opaque = image.colormap || image.format == dinrail::ImageFormat::BGR8;
            if (color.cols % 2 == 0 && color.rows % 2 == 0)
            {
                // I420 is what the encoder uses: it is much cheaper to convert it here than to let
                // the SDK convert RGBA frames
                cv::cvtColor(color,
                             image.yuv,
                             opaque ? cv::COLOR_BGR2YUV_I420 : cv::COLOR_BGRA2YUV_I420);
                const std::uint8_t* y = image.yuv.data;
                const std::uint8_t* u = y + color.total();
                const std::uint8_t* v = u + color.total() / 4;
                image.video->pushI420(y,
                                      u,
                                      v,
                                      color.cols,
                                      color.rows,
                                      {stamp.sequenceNumber, stampTimeUs(stamp)});
            } else
            {
                cv::cvtColor(color, image.rgba, opaque ? cv::COLOR_BGR2RGBA : cv::COLOR_BGRA2RGBA);
                image.video->pushFrame(image.rgba.data,
                                       image.rgba.cols,
                                       image.rgba.rows,
                                       {stamp.sequenceNumber, stampTimeUs(stamp)});
            }
        }
    }
}

void DinRailMultipleImagesNWSLiveKit::removeClient(const std::string& identity)
{
    {
        // Destroyed after the lock is released, as it unpublishes the tracks
        std::optional<Client> removed;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto node = m_clients.extract(identity);
        if (node.empty())
        {
            return;
        }
        removed = std::move(node.mapped());
    }
    yCInfo(MULTIPLEIMAGES_NWS) << "Stopped streaming to" << identity;
}

void DinRailMultipleImagesNWSLiveKit::removeAllClients()
{
    // Destroyed after the lock is released, as it unpublishes the tracks
    std::map<std::string, Client> removed;
    std::lock_guard<std::mutex> lock(m_mutex);
    removed.swap(m_clients);
}

void DinRailMultipleImagesNWSLiveKit::publishClient(const std::string& identity,
                                                    std::uint64_t generation,
                                                    std::shared_ptr<Client> replaced)
{
    replaced.reset();

    struct TrackSpec
    {
        std::string name;
        bool data;
        cv::Size size;
        double fps;
        int bitrateKbps;
        VideoCodec codec;
    };
    IRoom* room = nullptr;
    std::vector<TrackSpec> specs;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto client = m_clients.find(identity);
        if (!m_room || client == m_clients.end() || client->second.generation != generation)
        {
            return;
        }
        room = m_room.get();
        for (const ClientStream& image : client->second.streams)
        {
            const cv::Size size = image.size;
            // A packed depth needs much more than the default bitrate of the room. Unless it is
            // set, it is a fraction of the bits per pixel of the raw image, with a minimum.
            const int bitrate = !image.packed ? 0
                                : m_depthVideoBitrateKbps > 0
                                    ? m_depthVideoBitrateKbps
                                    : std::clamp(static_cast<int>(kPackedBitsPerPixel * size.area()
                                                                  * client->second.fps / 1000.0),
                                                 1000,
                                                 100000);
            specs.push_back(
                {image.name, image.sentAsData(), size, client->second.fps, bitrate, image.codec});
        }
    }

    std::vector<std::unique_ptr<IVideoTrackPublisher>> videos(specs.size());
    std::vector<std::unique_ptr<IDataTrackPublisher>> depths(specs.size());
    bool published = true;
    for (std::size_t i = 0; i < specs.size() && published; ++i)
    {
        if (specs[i].data)
        {
            depths[i] = room->publishDataTrack(depthTrackName(identity, specs[i].name), identity);
            published = depths[i] != nullptr;
        } else
        {
            videos[i] = room->publishVideoTrack(videoTrackName(identity, specs[i].name),
                                                specs[i].size.width,
                                                specs[i].size.height,
                                                specs[i].fps,
                                                specs[i].bitrateKbps,
                                                specs[i].codec);
            published = videos[i] != nullptr;
        }
    }

    if (!published)
    {
        yCError(MULTIPLEIMAGES_NWS) << "Failed to publish the tracks for" << identity;
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto client = m_clients.find(identity);
        if (client == m_clients.end() || client->second.generation != generation)
        {
            // The request was replaced or removed meanwhile, so the new tracks are discarded.
            return;
        }
        if (!published)
        {
            // Nothing can be streamed to this client. The tracks are destroyed after the lock.
            replaced = std::make_shared<Client>(std::move(client->second));
            m_clients.erase(client);
            return;
        }
        for (std::size_t i = 0; i < specs.size(); ++i)
        {
            client->second.streams[i].video = std::move(videos[i]);
            if (depths[i])
            {
                client->second.streams[i].depth
                    = std::make_shared<DepthChannel>(std::move(depths[i]));
            }
        }
        client->second.ready = true;
    }
    yCInfo(MULTIPLEIMAGES_NWS) << "Streaming" << specs.size() << "images to" << identity;
}

void DinRailMultipleImagesNWSLiveKit::enqueueJob(std::function<void()> job)
{
    {
        std::lock_guard<std::mutex> lock(m_jobsMutex);
        if (m_stopWorker)
        {
            return;
        }
        m_jobs.push_back(std::move(job));
    }
    m_jobsCondition.notify_all();
}

void DinRailMultipleImagesNWSLiveKit::workerLoop()
{
    std::unique_lock<std::mutex> lock(m_jobsMutex);
    while (true)
    {
        m_jobsCondition.wait(lock, [this] { return m_stopWorker || !m_jobs.empty(); });
        if (m_stopWorker)
        {
            return;
        }
        std::function<void()> job = std::move(m_jobs.front());
        m_jobs.pop_front();
        m_jobRunning = true;

        lock.unlock();
        job();
        lock.lock();

        m_jobRunning = false;
        m_jobsCondition.notify_all();
    }
}

void DinRailMultipleImagesNWSLiveKit::stopWorker()
{
    {
        std::lock_guard<std::mutex> lock(m_jobsMutex);
        m_stopWorker = true;
        m_jobs.clear();
    }
    m_jobsCondition.notify_all();
    if (m_worker.joinable())
    {
        m_worker.join();
    }
}

void DinRailMultipleImagesNWSLiveKit::waitForPendingJobs()
{
    std::unique_lock<std::mutex> lock(m_jobsMutex);
    m_jobsCondition.wait(lock, [this] { return m_jobs.empty() && !m_jobRunning; });
}

namespace
{
constexpr std::chrono::seconds kUpdateRateWindow{2};
constexpr std::chrono::milliseconds kUpdateRateMinimumSpan{500};
} // namespace

std::chrono::steady_clock::duration DinRailMultipleImagesNWSLiveKit::updateSamplingTimeout() const
{
    return std::max<
        std::chrono::steady_clock::duration>(std::chrono::round<std::chrono::steady_clock::duration>(
                                                 std::chrono::duration<double>(3.0 * m_period)),
                                             std::chrono::seconds(1));
}

void DinRailMultipleImagesNWSLiveKit::sampleUpdates(std::chrono::steady_clock::time_point now)
{
    // Without recent samples the previous changes say nothing about the current ones
    if (!m_lastUpdateSample || now - *m_lastUpdateSample > updateSamplingTimeout())
    {
        m_updateTrackers.clear();
        m_updateStart = now;
    }
    m_lastUpdateSample = now;

    for (auto it = m_updateTrackers.begin(); it != m_updateTrackers.end();)
    {
        const auto sample = m_data.images.find(it->first);
        if (sample == m_data.images.end()
            || sample->second.status.state() == dinrail::ImageState::MISSING)
        {
            it = m_updateTrackers.erase(it);
        } else
        {
            ++it;
        }
    }
    for (const auto& [name, sample] : m_data.images)
    {
        if (sample.status.state() == dinrail::ImageState::MISSING)
        {
            continue;
        }
        const dinrail::Stamp stamp = sample.status ? m_data.stamp : sample.stamp;
        UpdateTracker& tracker = m_updateTrackers[name];
        if (tracker.last
            && (tracker.last->time != stamp.time
                || tracker.last->sequenceNumber != stamp.sequenceNumber))
        {
            tracker.changes.push_back(now);
        }
        tracker.last = stamp;
        while (!tracker.changes.empty() && now - tracker.changes.front() > kUpdateRateWindow)
        {
            tracker.changes.pop_front();
        }
    }
}

DinRailMultipleImagesNWSLiveKit::SourceDescription DinRailMultipleImagesNWSLiveKit::describeSource()
{
    SourceDescription description;
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_sensor == nullptr)
    {
        return description;
    }
    std::vector<std::string> names;
    if (!m_sensor->getImageNames(names).ok() || !m_sensor->getImages(m_data).ok())
    {
        return description;
    }

    description.attached = true;
    description.maxFps = 1.0 / m_period;
    description.stamp = m_data.stamp;
    const auto now = m_clock();
    const bool sampling = m_lastUpdateSample && m_updateStart
                          && now - *m_lastUpdateSample <= updateSamplingTimeout();
    const auto span = sampling ? std::min<std::chrono::steady_clock::duration>(now - *m_updateStart,
                                                                               kUpdateRateWindow)
                               : std::chrono::steady_clock::duration::zero();
    for (const std::string& name : names)
    {
        const auto sample = m_data.images.find(name);
        ImageDescription image;
        image.name = name;
        if (sample != m_data.images.end())
        {
            image.state = sample->second.status.state();
            image.stamp = sample->second.status ? m_data.stamp : sample->second.stamp;
            if (const auto format = formatOf(sample->second.image))
            {
                image.format = *format;
                image.width = sample->second.image.cols;
                image.height = sample->second.image.rows;
            }
        }
        if (const auto tracker = m_updateTrackers.find(name);
            span >= kUpdateRateMinimumSpan && tracker != m_updateTrackers.end())
        {
            const auto changes
                = std::count_if(tracker->second.changes.begin(),
                                tracker->second.changes.end(),
                                [&](auto time) { return now - time <= kUpdateRateWindow; });
            image.updateRate
                = static_cast<double>(changes) / std::chrono::duration<double>(span).count();
        }
        description.images.push_back(std::move(image));
    }
    return description;
}

std::string DinRailMultipleImagesNWSLiveKit::handleConfigure(const std::string& caller,
                                                             const std::string& payload)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    ConfigureReply reply;
    const auto reject = [&](dinrail::StatusCode code, const std::string& message) {
        yCWarning(MULTIPLEIMAGES_NWS) << "Rejected the request of" << caller << ":" << message;
        reply.status = code;
        reply.message = message;
        return encode(reply);
    };

    ConfigureRequest request;
    if (!decode(payload, request))
    {
        const auto version = peekVersion(payload);
        if (version && *version != kProtocolVersion)
        {
            return reject(dinrail::StatusCode::FailedPrecondition,
                          "Unsupported protocol version " + std::to_string(*version)
                              + ", the server uses " + std::to_string(kProtocolVersion)
                              + ": update or reload the client");
        }
        return reject(dinrail::StatusCode::InvalidArgument, "Malformed request");
    }
    if (m_sensor == nullptr || !m_room)
    {
        return reject(dinrail::StatusCode::FailedPrecondition, "No device is attached");
    }
    if (request.images.empty())
    {
        // An empty request stops the streaming to the client. The tracks are destroyed by the
        // worker thread, as the SDK cannot unpublish them in the handler of an RPC.
        std::shared_ptr<Client> removed;
        if (auto previous = m_clients.extract(caller))
        {
            removed = std::make_shared<Client>(std::move(previous.mapped()));
            yCInfo(MULTIPLEIMAGES_NWS) << "Stopped streaming to" << caller;
        }
        enqueueJob([removed = std::move(removed)]() mutable { removed.reset(); });
        return encode(reply);
    }
    if (m_clients.find(caller) == m_clients.end() && m_clients.size() >= m_maxClients)
    {
        return reject(dinrail::StatusCode::ResourceExhausted,
                      "The maximum number of clients was reached");
    }
    if (!m_sensor->getImages(m_data).ok())
    {
        return reject(dinrail::StatusCode::Unavailable,
                      "The attached device cannot provide the images");
    }

    // Validate the whole request before changing anything.
    const double maxFps = (1.0 / m_period) * (1.0 + 1e-6);
    if (request.fps < 0.0 || request.fps > maxFps)
    {
        return reject(dinrail::StatusCode::InvalidArgument,
                      "The rate must be positive and not higher than the maximum one");
    }
    Client client;
    // A rate of 0 means the maximum one
    client.fps = request.fps > 0.0 ? request.fps : 1.0 / m_period;
    client.interval = std::chrono::round<std::chrono::nanoseconds>(
        std::chrono::duration<double>(1.0 / client.fps));
    const auto isRequested = [&client](const std::string& name) {
        return std::any_of(client.streams.begin(),
                           client.streams.end(),
                           [&](const ClientStream& stream) {
                               return std::any_of(stream.members.begin(),
                                                  stream.members.end(),
                                                  [&](const StreamMember& member) {
                                                      return member.name == name;
                                                  });
                           });
    };
    for (const ImageRequest& requested : request.images)
    {
        if (isRequested(requested.name))
        {
            return reject(dinrail::StatusCode::InvalidArgument,
                          "The image " + requested.name + " is requested more than once");
        }
        const auto sample = m_data.images.find(requested.name);
        if (sample == m_data.images.end())
        {
            return reject(dinrail::StatusCode::NotFound, "Unknown image " + requested.name);
        }
        if (sample->second.status.state() == dinrail::ImageState::MISSING)
        {
            return reject(dinrail::StatusCode::Unavailable,
                          "The image " + requested.name + " is not available");
        }
        const auto format = formatOf(sample->second.image);
        if (!format)
        {
            return reject(dinrail::StatusCode::Unimplemented,
                          "The image " + requested.name + " has an unsupported format");
        }
        const auto transform = ImageStreamTransform::compute(sample->second.image.size(),
                                                             requested.width,
                                                             requested.height);
        if (!transform)
        {
            return reject(dinrail::StatusCode::InvalidArgument,
                          "The size requested for " + requested.name
                              + " is invalid or larger than the native one");
        }

        ClientStream image;
        image.name = requested.group.empty() ? requested.name : groupStreamName(requested.group);
        image.group = requested.group;
        image.members.push_back({requested.name, *transform, cv::Point(0, 0)});
        image.size = transform->size();
        image.format = *format;
        if (!requested.render.empty())
        {
            if ((requested.render != kRenderColormap && requested.render != kRenderPacked
                 && requested.render != kRenderLossless)
                || *format != dinrail::ImageFormat::DEPTH16)
            {
                return reject(dinrail::StatusCode::InvalidArgument,
                              "The rendering of " + requested.name
                                  + " is unknown or it is not a depth image");
            }
        }
        if (requested.render == kRenderColormap)
        {
            const bool defaultRange = requested.rangeMin == 0.0 && requested.rangeMax == 0.0;
            if (!defaultRange
                && !(requested.rangeMin >= 0.0 && requested.rangeMax > requested.rangeMin))
            {
                return reject(dinrail::StatusCode::InvalidArgument,
                              "The depth range of " + requested.name + " is not valid");
            }
            image.colormap = true;
            image.rangeMin = defaultRange ? kDefaultColormapMin : requested.rangeMin;
            image.rangeMax = defaultRange ? kDefaultColormapMax : requested.rangeMax;
        } else if (requested.render == kRenderPacked)
        {
            const cv::Size size = transform->size();
            if (size.width % 2 != 0 || size.height % 2 != 0)
            {
                return reject(dinrail::StatusCode::InvalidArgument,
                              "The size of " + requested.name
                                  + " must be even to pack it in a video");
            }
            DepthPackingParams params;
            if (requested.packRangeMm != 0.0)
            {
                params.rangeMm = requested.packRangeMm;
            }
            if (requested.packStepMm != 0.0)
            {
                params.stepMm = requested.packStepMm;
            }
            try
            {
                image.packing.emplace(params, m_packingThreads);
            } catch (const std::invalid_argument& e)
            {
                return reject(dinrail::StatusCode::InvalidArgument,
                              "The packing of " + requested.name + " is not valid: " + e.what());
            }
            image.packed = true;
            image.packRangeMm = params.rangeMm;
            image.packStepMm = params.stepMm;
        }
        image.codec = m_videoCodec;
        if (!requested.codec.empty())
        {
            const auto codec = videoCodecFromString(requested.codec);
            if (!codec || image.sentAsData())
            {
                return reject(dinrail::StatusCode::InvalidArgument,
                              "The codec of " + requested.name
                                  + " is unknown, or the image is not sent as a video");
            }
            image.codec = *codec;
        }
        client.pixelRate += static_cast<double>(transform->size().area()) * client.fps;

        const auto sameGroup = requested.group.empty()
                                   ? client.streams.end()
                                   : std::find_if(client.streams.begin(),
                                                  client.streams.end(),
                                                  [&](const ClientStream& stream) {
                                                      return stream.group == requested.group;
                                                  });
        if (sameGroup == client.streams.end())
        {
            client.streams.push_back(std::move(image));
            continue;
        }
        if (sameGroup->format != image.format || sameGroup->colormap != image.colormap
            || sameGroup->rangeMin != image.rangeMin || sameGroup->rangeMax != image.rangeMax
            || sameGroup->packed != image.packed || sameGroup->packRangeMm != image.packRangeMm
            || sameGroup->packStepMm != image.packStepMm || sameGroup->codec != image.codec)
        {
            return reject(dinrail::StatusCode::InvalidArgument,
                          "The image " + requested.name + " cannot be in the group "
                              + requested.group
                              + ": the images of a group need the same format, rendering and "
                                "codec");
        }
        sameGroup->members.push_back(std::move(image.members.front()));
    }

    // The images of a group are put one after the other, so that they make a single image
    for (ClientStream& stream : client.streams)
    {
        if (!layoutMembers(stream))
        {
            return reject(dinrail::StatusCode::InvalidArgument,
                          "The images of the group " + stream.group
                              + " must have the same width or the same height");
        }
        if (stream.sentAsData() && static_cast<std::uint64_t>(stream.size.area()) > kMaxDepthPixels)
        {
            return reject(dinrail::StatusCode::InvalidArgument,
                          "The depth image of " + stream.name + " is too large");
        }
    }
    for (std::size_t i = 0; i < client.streams.size(); ++i)
    {
        if (std::any_of(client.streams.begin(),
                        client.streams.begin() + static_cast<std::ptrdiff_t>(i),
                        [&](const ClientStream& other) {
                            return other.name == client.streams[i].name;
                        }))
        {
            return reject(dinrail::StatusCode::InvalidArgument,
                          "The name " + client.streams[i].name + " is used more than once");
        }
    }

    if (m_maxTotalPixelRate > 0.0)
    {
        double total = client.pixelRate;
        for (const auto& [identity, other] : m_clients)
        {
            total += identity == caller ? 0.0 : other.pixelRate;
        }
        if (total > m_maxTotalPixelRate)
        {
            return reject(dinrail::StatusCode::ResourceExhausted,
                          "The requested pixel rate exceeds the available one");
        }
    }

    // A new request replaces the previous one of the same client. The tracks of the old request are
    // removed and the ones of the new request are published by the worker thread, as the SDK
    // cannot do it in the handler of an RPC. Until then, nothing is streamed to the client.
    client.generation = ++m_lastGeneration;
    for (const ClientStream& image : client.streams)
    {
        for (const StreamMember& member : image.members)
        {
            const cv::Size size = member.transform.size();
            ImageStream stream;
            stream.name = member.name;
            // A depth image rendered with colors is sent as a color video
            stream.format = image.colormap ? dinrail::ImageFormat::BGR8 : image.format;
            stream.width = size.width;
            stream.height = size.height;
            stream.track = image.sentAsData() ? depthTrackName(caller, image.name)
                                              : videoTrackName(caller, image.name);
            stream.render = image.colormap ? kRenderColormap : image.packed ? kRenderPacked : "";
            stream.packRangeMm = image.packRangeMm;
            stream.packStepMm = image.packStepMm;
            stream.codec = image.sentAsData() ? "" : videoCodecToString(image.codec);
            stream.group = image.group;
            stream.x = member.offset.x;
            stream.y = member.offset.y;
            stream.frameWidth = image.size.width;
            stream.frameHeight = image.size.height;
            reply.images.push_back(std::move(stream));
        }
    }
    reply.fps = client.fps;

    std::shared_ptr<Client> replaced;
    if (auto previous = m_clients.extract(caller))
    {
        replaced = std::make_shared<Client>(std::move(previous.mapped()));
    }
    const std::uint64_t generation = client.generation;
    m_clients[caller] = std::move(client);
    enqueueJob([this, caller, generation, replaced = std::move(replaced)]() mutable {
        publishClient(caller, generation, std::move(replaced));
    });
    return encode(reply);
}

std::string DinRailMultipleImagesNWSLiveKit::handleGetIntrinsics(const std::string& caller,
                                                                 const std::string& payload)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    IntrinsicsReply reply;
    const auto fail = [&](dinrail::StatusCode code) {
        reply.status = code;
        return encode(reply);
    };

    std::string imageName;
    if (!decodeIntrinsicsRequest(payload, imageName))
    {
        return fail(dinrail::StatusCode::InvalidArgument);
    }
    if (m_sensor == nullptr)
    {
        return fail(dinrail::StatusCode::FailedPrecondition);
    }
    const auto client = m_clients.find(caller);
    if (client == m_clients.end())
    {
        return fail(dinrail::StatusCode::FailedPrecondition);
    }
    const StreamMember* member = nullptr;
    for (const ClientStream& stream : client->second.streams)
    {
        const auto found = std::find_if(stream.members.begin(),
                                        stream.members.end(),
                                        [&](const StreamMember& candidate) {
                                            return candidate.name == imageName;
                                        });
        if (found != stream.members.end())
        {
            member = &*found;
        }
    }
    if (member == nullptr)
    {
        return fail(dinrail::StatusCode::NotFound);
    }

    dinrail::CameraIntrinsics native;
    if (const dinrail::Status status = m_sensor->getImageIntrinsics(imageName, native);
        !status.ok())
    {
        return fail(status.code());
    }
    reply.intrinsics = member->transform.transformIntrinsics(native);
    return encode(reply);
}

std::string DinRailMultipleImagesNWSLiveKit::handleGetFrameNames(const std::string& caller)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    FrameNamesReply reply;
    const auto client = m_clients.find(caller);
    if (m_sensor == nullptr || client == m_clients.end())
    {
        reply.status = dinrail::StatusCode::FailedPrecondition;
        return encode(reply);
    }

    std::unordered_map<std::string, std::string> frameNames;
    if (const dinrail::Status status = m_sensor->getImagesFrameNames(frameNames); !status.ok())
    {
        reply.status = status.code();
        return encode(reply);
    }
    for (const ClientStream& stream : client->second.streams)
    {
        for (const StreamMember& member : stream.members)
        {
            if (const auto name = frameNames.find(member.name); name != frameNames.end())
            {
                reply.frameNames.emplace(*name);
            }
        }
    }
    return encode(reply);
}

std::string DinRailMultipleImagesNWSLiveKit::handleGetExtrinsics(const std::string& caller,
                                                                 const std::string& payload)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    ExtrinsicsReply reply;
    std::string referenceFrameName;
    if (!decodeExtrinsicsRequest(payload, referenceFrameName))
    {
        reply.status = dinrail::StatusCode::InvalidArgument;
        return encode(reply);
    }
    const auto client = m_clients.find(caller);
    if (m_sensor == nullptr || client == m_clients.end())
    {
        reply.status = dinrail::StatusCode::FailedPrecondition;
        return encode(reply);
    }

    dinrail::ImagesExtrinsics extrinsics;
    if (const dinrail::Status status
        = m_sensor->getImagesExtrinsics(referenceFrameName, extrinsics);
        !status.ok())
    {
        reply.status = status.code();
        return encode(reply);
    }
    reply.extrinsics.stamp = extrinsics.stamp;
    for (const ClientStream& stream : client->second.streams)
    {
        for (const StreamMember& member : stream.members)
        {
            if (const auto transform = extrinsics.transforms.find(member.name);
                transform != extrinsics.transforms.end())
            {
                reply.extrinsics.transforms.emplace(*transform);
            }
        }
    }
    return encode(reply);
}
