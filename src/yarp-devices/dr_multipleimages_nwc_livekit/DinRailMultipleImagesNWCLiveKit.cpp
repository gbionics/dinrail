// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "DinRailMultipleImagesNWCLiveKit.h"

#include "LiveKitToken.h"

#include <yarp/os/Bottle.h>
#include <yarp/os/LogComponent.h>
#include <yarp/os/LogStream.h>

#include <opencv2/imgproc.hpp>

#include <algorithm>

namespace
{
YARP_LOG_COMPONENT(MULTIPLEIMAGES_NWC, "dinrail.devices.dr_multipleimages_nwc_livekit")

using namespace dinrail::livekit_transport;
using namespace dinrail::multipleimages_livekit;

constexpr auto kRpcTimeout = std::chrono::milliseconds(2000);
constexpr auto kConfigurationRetryPeriod = std::chrono::milliseconds(1000);
// Frames and stamps that arrive without their counterpart are kept for a few cycles only.
constexpr std::size_t kMaxPendingEntries = 8;

template <class Map> void trim(Map& map)
{
    while (map.size() > kMaxPendingEntries)
    {
        map.erase(map.begin());
    }
}

} // namespace

DinRailMultipleImagesNWCLiveKit::~DinRailMultipleImagesNWCLiveKit()
{
    close();
}

void DinRailMultipleImagesNWCLiveKit::setRoomFactory(RoomFactory factory)
{
    m_roomFactory = std::move(factory);
}

bool DinRailMultipleImagesNWCLiveKit::parseImages(yarp::os::Searchable& config)
{
    const yarp::os::Bottle& group = config.findGroup("images");
    if (group.isNull() || group.size() < 2)
    {
        yCError(MULTIPLEIMAGES_NWC) << "The group 'images' with the requested images is required";
        return false;
    }

    const double fps = config.check("fps", yarp::os::Value(0.0)).asFloat64();
    if (config.check("fps") && fps <= 0.0)
    {
        yCError(MULTIPLEIMAGES_NWC) << "The parameter 'fps' must be positive, got" << fps;
        return false;
    }
    // Without it, the server uses its maximum rate
    m_fps = fps;

    m_requests.clear();
    for (int i = 1; i < group.size(); ++i)
    {
        const yarp::os::Bottle* entry = group.get(i).asList();
        if (entry == nullptr || entry->size() < 1 || !entry->get(0).isString())
        {
            yCError(MULTIPLEIMAGES_NWC) << "Each element of 'images' must be a group named as "
                                           "the image";
            return false;
        }
        ImageRequest request;
        request.name = entry->get(0).asString();
        request.width = entry->check("width", yarp::os::Value(0)).asInt32();
        request.height = entry->check("height", yarp::os::Value(0)).asInt32();
        if (request.name.empty() || entry->check("fps") || request.width < 0 || request.height < 0
            || (request.width == 0) != (request.height == 0))
        {
            yCError(MULTIPLEIMAGES_NWC) << "Invalid image" << request.name
                                        << ": 'width' and 'height' must be both set or both "
                                           "omitted, and the rate cannot be set for a single "
                                           "image, use the parameter 'fps'";
            return false;
        }
        if (std::any_of(m_requests.begin(), m_requests.end(), [&](const ImageRequest& other) {
                return other.name == request.name;
            }))
        {
            yCError(MULTIPLEIMAGES_NWC) << "The image" << request.name << "is listed twice";
            return false;
        }
        m_requests.push_back(std::move(request));
    }
    return true;
}

bool DinRailMultipleImagesNWCLiveKit::open(yarp::os::Searchable& config)
{
    close();

    if (!config.check("server_identity") || config.find("server_identity").asString().empty())
    {
        yCError(MULTIPLEIMAGES_NWC) << "The parameter 'server_identity' is required";
        return false;
    }
    m_serverIdentity = config.find("server_identity").asString();
    const double syncTolerance = config.check("sync_tolerance", yarp::os::Value(0.01)).asFloat64();
    if (syncTolerance < 0.0)
    {
        yCError(MULTIPLEIMAGES_NWC)
            << "Parameter 'sync_tolerance' cannot be negative, got" << syncTolerance;
        return false;
    }
    m_syncTolerance = std::chrono::round<std::chrono::nanoseconds>(
        std::chrono::duration<double>(syncTolerance));
    if (!parseImages(config))
    {
        return false;
    }

    // A client only needs to receive the tracks, and to send the RPC
    const auto connection = dinrail::livekit_token::readConnection(config,
                                                                   "",
                                                                   {.canSubscribe = true,
                                                                    .canPublish = false,
                                                                    .canPublishData = true});
    if (!connection)
    {
        return false;
    }
    const std::string& url = connection->url;
    const std::string& token = connection->token;
    const std::string& roomName = connection->roomName;

    std::shared_ptr<IRoom> room = m_roomFactory();
    if (!room)
    {
        yCError(MULTIPLEIMAGES_NWC) << "Failed to create the LiveKit room";
        return false;
    }

    RoomEvents events;
    events.participantConnected = [this](const std::string& identity) {
        if (identity == m_serverIdentity)
        {
            requestConfiguration();
        }
    };
    events.participantDisconnected = [this](const std::string& identity) {
        if (identity == m_serverIdentity)
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_configured = false;
        }
    };
    events.reconnected = [this] { requestConfiguration(); };
    events.disconnected = [this] {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_configured = false;
    };
    if (!room->connect(url, token, std::move(events)))
    {
        yCError(MULTIPLEIMAGES_NWC) << "Failed to connect to" << url;
        return false;
    }
    const std::string identity = room->localIdentity();
    if ((!roomName.empty() && room->roomName() != roomName) || identity.empty())
    {
        yCError(MULTIPLEIMAGES_NWC) << "Connected to the room" << room->roomName()
                                    << "instead of the requested" << roomName;
        room->disconnect();
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_room = room;
        for (const ImageRequest& request : m_requests)
        {
            m_images[request.name] = ImageState{};
        }
    }

    // The handlers are registered before the server publishes the tracks, not to miss them.
    for (const ImageRequest& request : m_requests)
    {
        const std::string name = request.name;
        room->subscribeVideo(m_serverIdentity,
                             videoTrackName(identity, name),
                             [this, name](const std::uint8_t* rgba,
                                          int width,
                                          int height,
                                          const std::optional<FrameMetadata>& metadata) {
                                 onVideoFrame(name, rgba, width, height, metadata);
                             });
        room->subscribeData(m_serverIdentity,
                            depthTrackName(identity, name),
                            [this, name](const std::vector<std::uint8_t>& payload,
                                         std::optional<std::uint64_t>) {
                                onDepthFrame(name, payload);
                            });
    }
    room->subscribeData(m_serverIdentity,
                        stampTrackName(identity),
                        [this](const std::vector<std::uint8_t>& payload,
                               std::optional<std::uint64_t>) { onStampMessage(payload); });

    if (const dinrail::Status status = configureStreams(); !status.ok())
    {
        yCError(MULTIPLEIMAGES_NWC) << "The server" << m_serverIdentity
                                    << "did not accept the request:" << status.ToString();
        close();
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(m_workerMutex);
        m_configurationRequested = false;
        m_stopWorker = false;
    }
    m_worker = std::thread(&DinRailMultipleImagesNWCLiveKit::workerLoop, this);
    return true;
}

bool DinRailMultipleImagesNWCLiveKit::close()
{
    {
        std::lock_guard<std::mutex> lock(m_workerMutex);
        m_stopWorker = true;
    }
    m_workerCondition.notify_all();
    if (m_worker.joinable())
    {
        m_worker.join();
    }

    std::shared_ptr<IRoom> room;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_configured = false;
        room = std::move(m_room);
    }
    // The room is disconnected without the lock, as the handlers take it.
    if (room)
    {
        room->unsubscribeAll();
        room->disconnect();
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    m_images.clear();
    m_pendingSets.clear();
    return true;
}

void DinRailMultipleImagesNWCLiveKit::requestConfiguration()
{
    {
        std::lock_guard<std::mutex> lock(m_workerMutex);
        m_configurationRequested = true;
    }
    m_workerCondition.notify_all();
}

void DinRailMultipleImagesNWCLiveKit::workerLoop()
{
    std::unique_lock<std::mutex> lock(m_workerMutex);
    while (true)
    {
        m_workerCondition.wait(lock, [this] { return m_stopWorker || m_configurationRequested; });
        if (m_stopWorker)
        {
            return;
        }
        m_configurationRequested = false;

        lock.unlock();
        const dinrail::Status status = configureStreams();
        lock.lock();

        if (!status.ok() && !m_stopWorker)
        {
            yCWarning(MULTIPLEIMAGES_NWC)
                << "Failed to configure the streams, retrying:" << status.ToString();
            m_workerCondition.wait_for(lock, kConfigurationRetryPeriod, [this] {
                return m_stopWorker || m_configurationRequested;
            });
            m_configurationRequested = true;
        }
    }
}

dinrail::Status DinRailMultipleImagesNWCLiveKit::callRpc(const std::string& method,
                                                         const std::string& payload,
                                                         std::string& response)
{
    std::shared_ptr<IRoom> room;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        room = m_room;
    }
    if (!room)
    {
        return dinrail::Status(dinrail::StatusCode::Unavailable);
    }
    if (!room->performRpc(m_serverIdentity, method, payload, kRpcTimeout, response))
    {
        return dinrail::Status(dinrail::StatusCode::Unavailable);
    }
    return dinrail::OkStatus();
}

dinrail::Status DinRailMultipleImagesNWCLiveKit::configureStreams()
{
    std::string response;
    if (const dinrail::Status status
        = callRpc(kConfigureMethod, encode(ConfigureRequest{m_fps, m_requests}), response);
        !status.ok())
    {
        return status;
    }
    ConfigureReply reply;
    if (!decode(response, reply))
    {
        return dinrail::Status(dinrail::StatusCode::DataLoss);
    }
    if (reply.status != dinrail::StatusCode::Ok)
    {
        yCError(MULTIPLEIMAGES_NWC) << "Request rejected by the server:" << reply.message;
        return dinrail::Status(reply.status);
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    if (reply.images.size() != m_requests.size())
    {
        return dinrail::Status(dinrail::StatusCode::DataLoss);
    }
    for (const ImageStream& stream : reply.images)
    {
        if (m_images.find(stream.name) == m_images.end())
        {
            return dinrail::Status(dinrail::StatusCode::DataLoss);
        }
    }
    // The server restarts the frame ids, so anything received before is not comparable.
    m_pendingSets.clear();
    for (const ImageStream& stream : reply.images)
    {
        ImageState& state = m_images[stream.name];
        state = ImageState{};
        state.stream = stream;
        state.streamKnown = true;
    }
    m_configured = true;
    return dinrail::OkStatus();
}

void DinRailMultipleImagesNWCLiveKit::onVideoFrame(const std::string& name,
                                                   const std::uint8_t* rgba,
                                                   int width,
                                                   int height,
                                                   const std::optional<FrameMetadata>& metadata)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_images.find(name);
    if (it == m_images.end() || !it->second.streamKnown || !metadata
        || usesDataTrack(it->second.stream.format))
    {
        return;
    }
    ImageState& state = it->second;
    if (width != state.stream.width || height != state.stream.height)
    {
        yCWarning(MULTIPLEIMAGES_NWC)
            << "Dropped a frame of" << name << "with size" << width << "x" << height << "instead of"
            << state.stream.width << "x" << state.stream.height;
        return;
    }

    const cv::Mat input(height, width, CV_8UC4, const_cast<std::uint8_t*>(rgba));
    cv::Mat frame;
    cv::cvtColor(input,
                 frame,
                 state.stream.format == dinrail::ImageFormat::BGR8 ? cv::COLOR_RGBA2BGR
                                                                   : cv::COLOR_RGBA2BGRA);
    storeFrame(state, metadata->frameId, std::move(frame));
}

void DinRailMultipleImagesNWCLiveKit::onDepthFrame(const std::string& name,
                                                   const std::vector<std::uint8_t>& payload)
{
    cv::Size expectedSize;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_images.find(name);
        if (it == m_images.end() || !it->second.streamKnown
            || !usesDataTrack(it->second.stream.format))
        {
            return;
        }
        expectedSize = {it->second.stream.width, it->second.stream.height};
    }

    std::uint32_t frameId{0};
    cv::Mat frame;
    if (!decodeDepthFrame(payload, frameId, frame, expectedSize))
    {
        yCWarning(MULTIPLEIMAGES_NWC) << "Dropped a malformed depth frame of" << name;
        return;
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_images.find(name);
    if (it == m_images.end() || !it->second.streamKnown || !usesDataTrack(it->second.stream.format))
    {
        return;
    }
    if (frame.cols != it->second.stream.width || frame.rows != it->second.stream.height)
    {
        yCWarning(MULTIPLEIMAGES_NWC)
            << "Dropped a depth frame of" << name << "with an unexpected size";
        return;
    }
    storeFrame(it->second, frameId, std::move(frame));
}

void DinRailMultipleImagesNWCLiveKit::onStampMessage(const std::vector<std::uint8_t>& payload)
{
    StampMessage message;
    if (!decode(std::string(payload.begin(), payload.end()), message))
    {
        yCWarning(MULTIPLEIMAGES_NWC) << "Dropped a malformed stamp message";
        return;
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    m_pendingSets.push_back(std::move(message));
    while (m_pendingSets.size() > kMaxPendingEntries)
    {
        m_pendingSets.pop_front();
    }
    commitSets();
}

void DinRailMultipleImagesNWCLiveKit::storeFrame(ImageState& state,
                                                 std::uint32_t frameId,
                                                 cv::Mat&& frame)
{
    state.frames[frameId] = std::move(frame);
    trim(state.frames);
    commitSets();
}

// The images sent together are published as a whole, once all of them were received, because
// they travel on different tracks and so they do not arrive at the same time.
void DinRailMultipleImagesNWCLiveKit::commitSets()
{
    for (auto set = m_pendingSets.rbegin(); set != m_pendingSets.rend(); ++set)
    {
        const bool complete = std::all_of(set->images.begin(),
                                          set->images.end(),
                                          [this](const StampMessage::Image& image) {
                                              const auto state = m_images.find(image.name);
                                              return state == m_images.end()
                                                     || state->second.frames.count(image.frameId)
                                                            > 0;
                                          });
        if (!complete)
        {
            continue;
        }

        for (const StampMessage::Image& image : set->images)
        {
            const auto it = m_images.find(image.name);
            if (it == m_images.end())
            {
                continue;
            }
            ImageState& state = it->second;
            const bool newer = !state.hasLatest
                               || static_cast<std::int32_t>(image.frameId - state.latestFrameId)
                                      > 0;
            if (newer)
            {
                state.latest = std::move(state.frames.at(image.frameId));
                state.latestStamp = image.stamp;
                state.latestFrameId = image.frameId;
                state.hasLatest = true;
            }
            // Whatever is not newer than the committed frame will not be used anymore.
            state.frames.erase(state.frames.begin(), state.frames.upper_bound(image.frameId));
        }
        // The sets that are older than the committed one are dropped.
        m_pendingSets.erase(m_pendingSets.begin(), set.base());
        return;
    }
}

dinrail::Status DinRailMultipleImagesNWCLiveKit::getImageNames(std::vector<std::string>& imageNames)
{
    imageNames.clear();
    for (const ImageRequest& request : m_requests)
    {
        imageNames.push_back(request.name);
    }
    return dinrail::OkStatus();
}

dinrail::Status DinRailMultipleImagesNWCLiveKit::getImages(dinrail::MultipleImagesData& data)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_room || !m_configured)
    {
        return dinrail::Status(dinrail::StatusCode::Unavailable);
    }

    // The stamp of the set is the one of the most recent image.
    const dinrail::Stamp* setStamp = nullptr;
    for (const auto& [name, state] : m_images)
    {
        if (state.hasLatest && (setStamp == nullptr || state.latestStamp.time > setStamp->time))
        {
            setStamp = &state.latestStamp;
        }
    }
    if (setStamp != nullptr)
    {
        data.stamp = *setStamp;
    }

    std::erase_if(data.images, [this](const auto& entry) {
        return m_images.find(entry.first) == m_images.end();
    });
    for (const ImageRequest& request : m_requests)
    {
        const ImageState& state = m_images.at(request.name);
        dinrail::ImageSample& sample = data.images[request.name];
        if (!state.hasLatest)
        {
            sample.status = dinrail::ImageState::MISSING;
            continue;
        }
        state.latest.copyTo(sample.image);
        const auto difference = state.latestStamp.time > setStamp->time
                                    ? state.latestStamp.time - setStamp->time
                                    : setStamp->time - state.latestStamp.time;
        if (difference <= m_syncTolerance)
        {
            sample.status = dinrail::ImageState::VALID;
            sample.stamp = *setStamp;
        } else
        {
            sample.status = dinrail::ImageState::NOT_SYNCHRONIZED;
            sample.stamp = state.latestStamp;
        }
    }
    return dinrail::OkStatus();
}

dinrail::Status
DinRailMultipleImagesNWCLiveKit::getImageIntrinsics(const std::string& imageName,
                                                    dinrail::CameraIntrinsics& intrinsics)
{
    if (std::none_of(m_requests.begin(), m_requests.end(), [&](const ImageRequest& request) {
            return request.name == imageName;
        }))
    {
        return dinrail::Status(dinrail::StatusCode::NotFound);
    }

    std::string response;
    if (const dinrail::Status status
        = callRpc(kGetIntrinsicsMethod, encodeIntrinsicsRequest(imageName), response);
        !status.ok())
    {
        return status;
    }
    IntrinsicsReply reply;
    if (!decode(response, reply))
    {
        return dinrail::Status(dinrail::StatusCode::DataLoss);
    }
    if (reply.status == dinrail::StatusCode::Ok)
    {
        intrinsics = std::move(reply.intrinsics);
    }
    return dinrail::Status(reply.status);
}

dinrail::Status DinRailMultipleImagesNWCLiveKit::getImagesFrameNames(
    std::unordered_map<std::string, std::string>& frameNames)
{
    std::string response;
    if (const dinrail::Status status = callRpc(kGetFrameNamesMethod, "{}", response); !status.ok())
    {
        return status;
    }
    FrameNamesReply reply;
    if (!decode(response, reply))
    {
        return dinrail::Status(dinrail::StatusCode::DataLoss);
    }
    if (reply.status != dinrail::StatusCode::Ok)
    {
        return dinrail::Status(reply.status);
    }
    if (reply.frameNames.size() != m_requests.size())
    {
        return dinrail::Status(dinrail::StatusCode::DataLoss);
    }

    std::erase_if(frameNames, [&](const auto& entry) {
        return reply.frameNames.find(entry.first) == reply.frameNames.end();
    });
    for (const auto& [name, frameName] : reply.frameNames)
    {
        frameNames[name].assign(frameName);
    }
    return dinrail::OkStatus();
}

dinrail::Status
DinRailMultipleImagesNWCLiveKit::getImagesExtrinsics(const std::string& referenceFrameName,
                                                     dinrail::ImagesExtrinsics& extrinsics)
{
    std::string response;
    if (const dinrail::Status status
        = callRpc(kGetExtrinsicsMethod, encodeExtrinsicsRequest(referenceFrameName), response);
        !status.ok())
    {
        return status;
    }
    ExtrinsicsReply reply;
    if (!decode(response, reply))
    {
        return dinrail::Status(dinrail::StatusCode::DataLoss);
    }
    if (reply.status != dinrail::StatusCode::Ok)
    {
        return dinrail::Status(reply.status);
    }
    if (reply.extrinsics.transforms.size() != m_requests.size())
    {
        return dinrail::Status(dinrail::StatusCode::DataLoss);
    }

    extrinsics.stamp = reply.extrinsics.stamp;
    std::erase_if(extrinsics.transforms, [&](const auto& entry) {
        return reply.extrinsics.transforms.find(entry.first) == reply.extrinsics.transforms.end();
    });
    for (const auto& [name, transform] : reply.extrinsics.transforms)
    {
        extrinsics.transforms[name] = transform;
    }
    return dinrail::OkStatus();
}
