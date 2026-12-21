// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "DinRailMultipleImagesNWCLiveKit.h"

#include "LiveKitToken.h"

#include <yarp/os/Bottle.h>
#include <yarp/os/LogComponent.h>
#include <yarp/os/LogStream.h>

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <functional>
#include <set>
#include <stdexcept>

namespace
{
YARP_LOG_COMPONENT(MULTIPLEIMAGES_NWC, "dinrail.devices.dr_multipleimages_nwc_livekit")

using namespace dinrail::livekit_transport;
using namespace dinrail::multipleimages_livekit;

constexpr auto kRpcTimeout = std::chrono::milliseconds(2000);
constexpr auto kConfigurationRetryPeriod = std::chrono::milliseconds(1000);
// Number of frames of each image that are kept, to find the ones that were sent together.
constexpr std::size_t kHistorySize = 8;

// The stream of an image is its own, or the one of its group
std::string streamNameOf(const ImageRequest& request)
{
    return request.group.empty() ? request.name : groupStreamName(request.group);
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
        const std::string encoding
            = entry->check("encoding", yarp::os::Value("lossless")).asString();
        if (encoding != "lossless" && encoding != "lossy")
        {
            yCError(MULTIPLEIMAGES_NWC) << "Invalid encoding of" << request.name << ":" << encoding
                                        << ", it must be 'lossless' or 'lossy'";
            return false;
        }
        const double rangeM = entry->check("range_m", yarp::os::Value(0.0)).asFloat64();
        const double stepMm = entry->check("step_mm", yarp::os::Value(0.0)).asFloat64();
        if (rangeM < 0.0 || stepMm < 0.0
            || ((entry->check("range_m") || entry->check("step_mm")) && encoding != "lossy"))
        {
            yCError(MULTIPLEIMAGES_NWC) << "Invalid image" << request.name
                                        << ": 'range_m' and 'step_mm' are positive, and they "
                                           "can be set only with the encoding 'lossy'";
            return false;
        }
        request.codec = entry->check("codec", yarp::os::Value("")).asString();
        if (!request.codec.empty() && !videoCodecFromString(request.codec))
        {
            yCError(MULTIPLEIMAGES_NWC)
                << "Invalid codec of" << request.name << ":" << request.codec
                << ", it must be vp8, vp9, h264, h265 or av1";
            return false;
        }
        if (encoding == "lossless" && entry->check("encoding"))
        {
            // Explicit, so that the server rejects it for an image that is not a depth
            request.render = kRenderLossless;
        }
        if (entry->check("group"))
        {
            request.group = entry->find("group").asString();
            if (request.group.empty())
            {
                yCError(MULTIPLEIMAGES_NWC)
                    << "Invalid group of" << request.name << ": it must not be empty";
                return false;
            }
        }
        if (encoding == "lossy")
        {
            request.render = kRenderPacked;
            request.packRangeMm = rangeM * 1000.0;
            request.packStepMm = stepMm;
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
    m_packingThreads = config.check("packing_threads", yarp::os::Value(0)).asInt32();
    if (m_packingThreads < 0)
    {
        yCError(MULTIPLEIMAGES_NWC)
            << "Parameter 'packing_threads' cannot be negative, got" << m_packingThreads;
        return false;
    }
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
            m_images[request.name].streamName = streamNameOf(request);
        }
    }

    // The handlers are registered before the server publishes the tracks, not to miss them. The
    // images of a group share the track.
    std::set<std::string> subscribed;
    for (const ImageRequest& request : m_requests)
    {
        const std::string name = streamNameOf(request);
        if (!subscribed.insert(name).second)
        {
            continue;
        }
        if (request.render == kRenderPacked)
        {
            room->subscribeI420(m_serverIdentity,
                                videoTrackName(identity, name),
                                [this, name](const I420Frame& frame,
                                             const std::optional<FrameMetadata>& metadata) {
                                    onPackedFrame(name, frame, metadata);
                                });
            continue;
        }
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
                                onDepthChunk(name, payload);
                            });
    }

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
    // The images of a group are in the same stream, so they must agree on its size
    std::map<std::string, cv::Size> frameSizes;
    for (const ImageStream& stream : reply.images)
    {
        const auto image = m_images.find(stream.name);
        if (image == m_images.end()
            || image->second.streamName
                   != (stream.group.empty() ? stream.name : groupStreamName(stream.group)))
        {
            return dinrail::Status(dinrail::StatusCode::DataLoss);
        }
        const cv::Size frameSize(stream.frameWidth, stream.frameHeight);
        if (frameSizes.emplace(image->second.streamName, frameSize).first->second != frameSize)
        {
            return dinrail::Status(dinrail::StatusCode::DataLoss);
        }
    }
    // The server restarts its stamps, so anything received before is not comparable.
    for (const ImageStream& stream : reply.images)
    {
        ImageState& state = m_images[stream.name];
        const std::string streamName = state.streamName;
        state = ImageState{};
        state.streamName = streamName;
        state.stream = stream;
        state.streamKnown = true;
        if (stream.render == kRenderPacked)
        {
            try
            {
                state.packing.emplace(DepthPackingParams{stream.packRangeMm, stream.packStepMm},
                                      m_packingThreads);
            } catch (const std::invalid_argument&)
            {
                state.streamKnown = false;
                return dinrail::Status(dinrail::StatusCode::DataLoss);
            }
        }
    }
    m_maxLag = reply.fps > 0.0 ? std::chrono::round<std::chrono::nanoseconds>(
                                     std::chrono::duration<double>(1.5 / reply.fps))
                               : std::chrono::nanoseconds::zero();
    m_configured = true;
    return dinrail::OkStatus();
}

std::vector<DinRailMultipleImagesNWCLiveKit::ImageState*>
DinRailMultipleImagesNWCLiveKit::streamImages(const std::string& streamName)
{
    std::vector<ImageState*> images;
    for (auto& [name, state] : m_images)
    {
        if (state.streamName != streamName)
        {
            continue;
        }
        if (!state.streamKnown)
        {
            return {};
        }
        images.push_back(&state);
    }
    return images;
}

void DinRailMultipleImagesNWCLiveKit::storeStream(const std::string& streamName,
                                                  const dinrail::Stamp& stamp,
                                                  cv::Mat&& frame)
{
    const std::vector<ImageState*> images = streamImages(streamName);
    for (ImageState* state : images)
    {
        const ImageStream& stream = state->stream;
        if (images.size() == 1 && stream.width == frame.cols && stream.height == frame.rows)
        {
            storeFrame(*state, stamp, std::move(frame));
            return;
        }
        // The part is copied, to not keep alive the image of the whole stream
        storeFrame(*state,
                   stamp,
                   frame(cv::Rect(stream.x, stream.y, stream.width, stream.height)).clone());
    }
}

void DinRailMultipleImagesNWCLiveKit::onVideoFrame(const std::string& streamName,
                                                   const std::uint8_t* rgba,
                                                   int width,
                                                   int height,
                                                   const std::optional<FrameMetadata>& metadata)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const std::vector<ImageState*> images = streamImages(streamName);
    if (images.empty() || !metadata || images.front()->stream.onDataTrack()
        || images.front()->packing)
    {
        return;
    }
    const ImageStream& stream = images.front()->stream;
    if (width != stream.frameWidth || height != stream.frameHeight)
    {
        yCWarning(MULTIPLEIMAGES_NWC)
            << "Dropped a frame of" << streamName << "with size" << width << "x" << height
            << "instead of" << stream.frameWidth << "x" << stream.frameHeight;
        return;
    }

    const cv::Mat input(height, width, CV_8UC4, const_cast<std::uint8_t*>(rgba));
    cv::Mat frame;
    cv::cvtColor(input,
                 frame,
                 stream.format == dinrail::ImageFormat::BGR8 ? cv::COLOR_RGBA2BGR
                                                             : cv::COLOR_RGBA2BGRA);
    storeStream(streamName,
                stampFromWire(metadata->sequenceNumber, metadata->timeUs),
                std::move(frame));
}

void DinRailMultipleImagesNWCLiveKit::onPackedFrame(const std::string& streamName,
                                                    const I420Frame& frame,
                                                    const std::optional<FrameMetadata>& metadata)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const std::vector<ImageState*> images = streamImages(streamName);
    if (images.empty() || !metadata || !images.front()->packing)
    {
        return;
    }
    ImageState& state = *images.front();
    if (frame.width != state.stream.frameWidth || frame.height != state.stream.frameHeight)
    {
        yCWarning(MULTIPLEIMAGES_NWC) << "Dropped a frame of" << streamName << "with size"
                                      << frame.width << "x" << frame.height << "instead of"
                                      << state.stream.frameWidth << "x" << state.stream.frameHeight;
        return;
    }

    const int chromaRows = (frame.height + 1) / 2;
    const int chromaCols = (frame.width + 1) / 2;
    const cv::Mat y(frame.height,
                    frame.width,
                    CV_8UC1,
                    const_cast<std::uint8_t*>(frame.y),
                    static_cast<std::size_t>(frame.yStride));
    const cv::Mat u(chromaRows,
                    chromaCols,
                    CV_8UC1,
                    const_cast<std::uint8_t*>(frame.u),
                    static_cast<std::size_t>(frame.uvStride));
    const cv::Mat v(chromaRows,
                    chromaCols,
                    CV_8UC1,
                    const_cast<std::uint8_t*>(frame.v),
                    static_cast<std::size_t>(frame.uvStride));
    cv::Mat depth;
    state.packing->unpack(y, u, v, depth);
    storeStream(streamName,
                stampFromWire(metadata->sequenceNumber, metadata->timeUs),
                std::move(depth));
}

void DinRailMultipleImagesNWCLiveKit::onDepthChunk(const std::string& streamName,
                                                   const std::vector<std::uint8_t>& payload)
{
    DepthChunk chunk;
    if (!readDepthChunkHeader(payload, chunk))
    {
        yCWarning(MULTIPLEIMAGES_NWC) << "Dropped a malformed depth chunk of" << streamName;
        return;
    }
    const auto matches = [&](const std::vector<ImageState*>& images) {
        return !images.empty() && images.front()->stream.onDataTrack()
               && chunk.width == static_cast<std::uint32_t>(images.front()->stream.frameWidth)
               && chunk.height == static_cast<std::uint32_t>(images.front()->stream.frameHeight);
    };
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!matches(streamImages(streamName)))
        {
            return;
        }
    }

    std::vector<std::uint16_t> pixels(chunk.count);
    if (!decodeDepthChunkPixels(payload, chunk, pixels.data()))
    {
        yCWarning(MULTIPLEIMAGES_NWC) << "Dropped a malformed depth chunk of" << streamName;
        return;
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    const std::vector<ImageState*> images = streamImages(streamName);
    if (!matches(images))
    {
        return;
    }
    addDepthChunk(*images.front(), chunk, pixels);
}

// The chunks of an image can be lost, so an image is published only when it is complete: if a newer
// one starts to arrive first, the incomplete one is discarded. The chunks of an image arrive in
// order, so the late ones are discarded.
void DinRailMultipleImagesNWCLiveKit::addDepthChunk(ImageState& state,
                                                    const DepthChunk& chunk,
                                                    const std::vector<std::uint16_t>& pixels)
{
    if (state.lastFinished && chunk.stamp.time < *state.lastFinished)
    {
        return;
    }
    if (state.assembly
        && (state.assembly->stamp.time != chunk.stamp.time
            || state.assembly->stamp.sequenceNumber != chunk.stamp.sequenceNumber))
    {
        if (chunk.stamp.time < state.assembly->stamp.time)
        {
            return;
        }
        DepthAssembly previous = std::move(*state.assembly);
        state.assembly.reset();
        discardDepth(state, previous);
    }
    if (!state.assembly)
    {
        state.assembly = DepthAssembly{chunk.stamp,
                                       cv::Mat::zeros(static_cast<int>(chunk.height),
                                                      static_cast<int>(chunk.width),
                                                      CV_16UC1),
                                       {},
                                       0};
    }

    DepthAssembly& assembly = *state.assembly;
    if (!assembly.receivedChunks.insert(chunk.start).second)
    {
        return;
    }
    std::copy(pixels.begin(), pixels.end(), assembly.image.ptr<std::uint16_t>(0) + chunk.start);
    assembly.receivedPixels += chunk.count;
    if (assembly.receivedPixels >= assembly.image.total())
    {
        DepthAssembly complete = std::move(assembly);
        state.assembly.reset();
        finishDepth(state, std::move(complete));
    }
}

void DinRailMultipleImagesNWCLiveKit::finishDepth(ImageState& state, DepthAssembly&& assembly)
{
    if (!state.lastFinished || assembly.stamp.time > *state.lastFinished)
    {
        state.lastFinished = assembly.stamp.time;
    }
    storeStream(state.streamName, assembly.stamp, std::move(assembly.image));
}

void DinRailMultipleImagesNWCLiveKit::discardDepth(ImageState& state, const DepthAssembly& assembly)
{
    if (!state.lastFinished || assembly.stamp.time > *state.lastFinished)
    {
        state.lastFinished = assembly.stamp.time;
    }

    // Without a message, the image would just be missing
    ++state.discardedDepth;
    const auto now = std::chrono::steady_clock::now();
    if (now - state.lastDiscardWarning > std::chrono::seconds(5))
    {
        yCWarning(MULTIPLEIMAGES_NWC)
            << "Discarded" << state.discardedDepth << "incomplete images of" << state.streamName
            << ": the link cannot carry them, request a smaller size, a lower rate or the lossy "
               "encoding";
        state.discardedDepth = 0;
        state.lastDiscardWarning = now;
    }
}
void DinRailMultipleImagesNWCLiveKit::storeFrame(ImageState& state,
                                                 const dinrail::Stamp& stamp,
                                                 cv::Mat&& frame)
{
    // The frames can arrive out of order, so the history is sorted by stamp. A frame that is sent
    // again replaces the previous one.
    auto position
        = std::find_if(state.history.begin(), state.history.end(), [&](const ReceivedFrame& other) {
              return other.stamp.time >= stamp.time;
          });
    if (position != state.history.end() && position->stamp.time == stamp.time
        && position->stamp.sequenceNumber == stamp.sequenceNumber)
    {
        position->image = std::move(frame);
        return;
    }
    state.history.insert(position, ReceivedFrame{stamp, std::move(frame)});
    if (state.history.size() > kHistorySize)
    {
        state.history.pop_front();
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

    // Each image is taken from the most recent set of frames that are synchronized, that is within
    // the tolerance of each other, as the images that were sent together do not arrive together.
    // A set that is too old is not used: then the most recent frame of each image is returned, and
    // the ones that are not synchronized with the others are reported as such.
    std::unordered_map<std::string, const ReceivedFrame*> chosen;
    std::chrono::nanoseconds newest{std::chrono::nanoseconds::min()};
    std::vector<std::chrono::nanoseconds> candidates;
    bool anyMissing = false;
    for (const auto& [name, state] : m_images)
    {
        anyMissing = anyMissing || state.history.empty();
        for (const ReceivedFrame& frame : state.history)
        {
            newest = std::max(newest, frame.stamp.time);
            candidates.push_back(frame.stamp.time);
        }
    }
    if (!anyMissing)
    {
        std::sort(candidates.begin(), candidates.end(), std::greater<>());
        candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
        for (const std::chrono::nanoseconds time : candidates)
        {
            if (newest - time > m_maxLag)
            {
                break;
            }
            std::unordered_map<std::string, const ReceivedFrame*> set;
            for (const auto& [name, state] : m_images)
            {
                // The newest frame that is not after the candidate
                const auto frame = std::find_if(state.history.rbegin(),
                                                state.history.rend(),
                                                [&](const ReceivedFrame& other) {
                                                    return other.stamp.time <= time;
                                                });
                if (frame == state.history.rend() || time - frame->stamp.time > m_syncTolerance)
                {
                    break;
                }
                set[name] = &*frame;
            }
            if (set.size() == m_images.size())
            {
                chosen = std::move(set);
                break;
            }
        }
    }
    if (chosen.empty())
    {
        for (const auto& [name, state] : m_images)
        {
            if (!state.history.empty())
            {
                chosen[name] = &state.history.back();
            }
        }
    }

    // The stamp of the set is the one of the most recent image.
    const dinrail::Stamp* setStamp = nullptr;
    for (const auto& [name, frame] : chosen)
    {
        if (setStamp == nullptr || frame->stamp.time > setStamp->time)
        {
            setStamp = &frame->stamp;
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
        dinrail::ImageSample& sample = data.images[request.name];
        const auto frame = chosen.find(request.name);
        if (frame == chosen.end())
        {
            sample.status = dinrail::ImageState::MISSING;
            continue;
        }
        frame->second->image.copyTo(sample.image);
        const auto difference = frame->second->stamp.time > setStamp->time
                                    ? frame->second->stamp.time - setStamp->time
                                    : setStamp->time - frame->second->stamp.time;
        if (difference <= m_syncTolerance)
        {
            sample.status = dinrail::ImageState::VALID;
            sample.stamp = *setStamp;
        } else
        {
            sample.status = dinrail::ImageState::NOT_SYNCHRONIZED;
            sample.stamp = frame->second->stamp;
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
