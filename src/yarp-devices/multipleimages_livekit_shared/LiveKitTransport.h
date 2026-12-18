// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_LIVEKIT_TRANSPORT_H
#define DINRAIL_LIVEKIT_TRANSPORT_H

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace dinrail::livekit_transport
{

/** Codec of a video track. `Default` leaves the choice to the SDK (VP8 unless it is configured). */
enum class VideoCodec
{
    Default,
    VP8,
    VP9,
    H264,
    H265,
    AV1
};

/** Codec from its name (`vp8`, `vp9`, `h264`, `h265` or `av1`, in any case), if it is valid. */
std::optional<VideoCodec> videoCodecFromString(const std::string& name);
/** Lower case name of a codec, empty for `Default`. */
std::string videoCodecToString(VideoCodec codec);

/**
 * @brief Metadata attached to each published video frame: the stamp of the image, so that it is
 * never separated from it (the timestamp of a received WebRTC frame is not guaranteed to match the
 * one of the publisher).
 */
struct FrameMetadata
{
    std::int32_t sequenceNumber{0};
    std::uint64_t timeUs{0};
};

/**
 * @brief Planes of an I420 video frame: the luma has the size of the image, and the two chroma
 * planes have half the rows and columns, rounded up.
 */
struct I420Frame
{
    const std::uint8_t* y{nullptr};
    const std::uint8_t* u{nullptr};
    const std::uint8_t* v{nullptr};
    int yStride{0};
    int uvStride{0};
    int width{0};
    int height{0};
};

/**
 * @brief Video track published by this participant. Destroying it unpublishes the track.
 */
class IVideoTrackPublisher
{
public:
    virtual ~IVideoTrackPublisher();

    /**
     * @brief Publish an RGBA frame, that must have the size used to publish the track.
     */
    virtual bool
    pushFrame(const std::uint8_t* rgba, int width, int height, const FrameMetadata& metadata) = 0;

    /**
     * @brief Publish an I420 frame with the planes tightly packed (the stride of the luma is the
     * width, and the one of the chroma is half of it, rounded up), that must have the size used to
     * publish the track. Unlike an RGBA frame, its values reach the encoder as they are.
     */
    virtual bool pushI420(const std::uint8_t* y,
                          const std::uint8_t* u,
                          const std::uint8_t* v,
                          int width,
                          int height,
                          const FrameMetadata& metadata) = 0;
};

/**
 * @brief Channel of messages from this participant to another one, in order and without loss
 * once a message is accepted. Destroying it closes the channel.
 */
class IDataTrackPublisher
{
public:
    virtual ~IDataTrackPublisher();

    /**
     * @return false if the message was dropped because the receiver is not keeping up.
     */
    virtual bool push(std::vector<std::uint8_t>&& payload, std::uint64_t userTimestampUs) = 0;
};

using VideoFrameHandler = std::function<void(const std::uint8_t* rgba,
                                             int width,
                                             int height,
                                             const std::optional<FrameMetadata>& metadata)>;
using I420FrameHandler
    = std::function<void(const I420Frame& frame, const std::optional<FrameMetadata>& metadata)>;
using DataFrameHandler = std::function<void(const std::vector<std::uint8_t>& payload,
                                            std::optional<std::uint64_t> userTimestampUs)>;

/**
 * @brief Handler of an RPC request. It receives the identity of the caller and the request
 * payload, and returns the response payload. An exception results in an RPC error.
 */
using RpcHandler
    = std::function<std::string(const std::string& callerIdentity, const std::string& payload)>;

/**
 * @brief Notifications from the room. They can be called from any thread.
 */
struct RoomEvents
{
    std::function<void(const std::string& identity)> participantConnected;
    std::function<void(const std::string& identity)> participantDisconnected;
    std::function<void()> reconnected;
    std::function<void()> disconnected;
};

/**
 * @brief Minimal view of a LiveKit room used by the multiple images devices.
 *
 * Keeping this interface small allows to test the devices without a LiveKit server.
 */
class IRoom
{
public:
    virtual ~IRoom();

    virtual bool connect(const std::string& url, const std::string& token, RoomEvents events) = 0;
    virtual void disconnect() = 0;

    virtual std::string roomName() const = 0;
    virtual std::string localIdentity() const = 0;

    // Publishing side. A bitrate of 0 is the default one of the room.
    virtual std::unique_ptr<IVideoTrackPublisher>
    publishVideoTrack(const std::string& name,
                      int width,
                      int height,
                      double maxFramerate,
                      int maxBitrateKbps = 0,
                      VideoCodec codec = VideoCodec::Default) = 0;
    /** Channel of messages with the given name, that only the participant `destinationIdentity`
     * receives. */
    virtual std::unique_ptr<IDataTrackPublisher>
    publishDataTrack(const std::string& name, const std::string& destinationIdentity) = 0;
    virtual void registerRpcHandler(const std::string& method, RpcHandler handler) = 0;

    // Subscribing side. A room does not subscribe to any track, except for the ones that it asks
    // for here, so that no bandwidth is used for the tracks of the other participants.
    virtual bool performRpc(const std::string& destinationIdentity,
                            const std::string& method,
                            const std::string& payload,
                            std::chrono::milliseconds timeout,
                            std::string& response) = 0;
    virtual void subscribeVideo(const std::string& publisherIdentity,
                                const std::string& trackName,
                                VideoFrameHandler handler) = 0;
    // Like subscribeVideo(), but the frames are delivered as they were decoded, in I420
    virtual void subscribeI420(const std::string& publisherIdentity,
                               const std::string& trackName,
                               I420FrameHandler handler) = 0;
    virtual void subscribeData(const std::string& publisherIdentity,
                               const std::string& trackName,
                               DataFrameHandler handler) = 0;
    virtual void unsubscribeAll() = 0;
};

using RoomFactory = std::function<std::unique_ptr<IRoom>()>;

/**
 * @brief Create a room backed by the LiveKit C++ SDK.
 */
std::unique_ptr<IRoom> createSdkRoom();

} // namespace dinrail::livekit_transport

#endif // DINRAIL_LIVEKIT_TRANSPORT_H
