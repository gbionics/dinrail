// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_MULTIPLEIMAGES_LIVEKIT_PROTOCOL_H
#define DINRAIL_MULTIPLEIMAGES_LIVEKIT_PROTOCOL_H

#include <dinrail/IMultipleImages.h>
#include <dinrail/IPreciselyTimed.h>
#include <dinrail/Status.h>

#include <opencv2/core/mat.hpp>

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

/**
 * Wire protocol between `dr_multipleimages_nws_livekit` and `dr_multipleimages_nwc_livekit`.
 *
 * - Each client sends a `configure` RPC to the server with the images, size and rate it wants.
 * - The server publishes, only for that client: a video track for each BGR8/BGRA8 image and a
 *   data track for each DEPTH16 image. Every frame carries the stamp of its image, so that it is
 *   never separated from it: in the metadata of the video frames (`frame_id` is the sequence
 *   number and `user_timestamp` the time in microseconds), and in the header of the depth frames.
 * - The calibration (intrinsics, frame names, extrinsics) is requested through RPC.
 *
 * Requests and replies are UTF-8 JSON strings. The tracks are named after the identity of the
 * client, so that the tracks of different clients never collide.
 */
namespace dinrail::multipleimages_livekit
{

inline constexpr int kProtocolVersion = 4;

inline constexpr const char* kConfigureMethod = "dinrail.multipleimages.configure";
inline constexpr const char* kGetIntrinsicsMethod = "dinrail.multipleimages.get_intrinsics";
inline constexpr const char* kGetFrameNamesMethod = "dinrail.multipleimages.get_frame_names";
inline constexpr const char* kGetExtrinsicsMethod = "dinrail.multipleimages.get_extrinsics";

/** Protocol version declared by a JSON request or reply, if it has a valid one. */
std::optional<int> peekVersion(const std::string& payload);

/** Name of the video track of an image sent to a client. */
std::string videoTrackName(const std::string& clientIdentity, const std::string& imageName);
/** Name of the data track with the frames of a depth image sent to a client. */
std::string depthTrackName(const std::string& clientIdentity, const std::string& imageName);

/** The time of a stamp is sent in microseconds, so its resolution on the network is 1 us. */
inline std::uint64_t stampTimeUs(const Stamp& stamp)
{
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(stamp.time).count();
    return us > 0 ? static_cast<std::uint64_t>(us) : 0;
}

inline Stamp stampFromWire(std::int32_t sequenceNumber, std::uint64_t timeUs)
{
    return Stamp{std::chrono::microseconds(static_cast<std::int64_t>(timeUs)), sequenceNumber};
}

/** Image requested by a client. A width or height of 0 means the native one. */
struct ImageRequest
{
    std::string name;
    int width{0};
    int height{0};

    /**
     * How the image is rendered before being sent. It is empty to send the image as it is, or
     * `colormap` to send a DEPTH16 image as a color video, for example to show it in a browser: the
     * depth between `rangeMin` and `rangeMax` (in millimetres, or both 0 for the default range) is
     * mapped to colors, and the pixels without a measurement are black.
     */
    std::string render;
    double rangeMin{0.0};
    double rangeMax{0.0};
};

inline constexpr const char* kRenderColormap = "colormap";
inline constexpr double kDefaultColormapMin = 200.0;
inline constexpr double kDefaultColormapMax = 5000.0;

struct ConfigureRequest
{
    /**
     * Rate at which the images are sent. It is the same for all of them, so that they are always
     * sent together, from the same acquisition. 0 means the maximum rate of the server. It is not
     * used if the list of images is empty.
     */
    double fps{0.0};
    std::vector<ImageRequest> images;
};

/** How an image is sent: DEPTH16 images use a data track, the other ones a video track. */
inline bool usesDataTrack(ImageFormat format)
{
    return format == ImageFormat::DEPTH16;
}

/** Image streamed to a client, with the size that the client will receive. */
struct ImageStream
{
    std::string name;
    ImageFormat format{ImageFormat::BGR8};
    int width{0};
    int height{0};
    std::string track;
};

struct ConfigureReply
{
    StatusCode status{StatusCode::Ok};
    std::string message;
    std::vector<ImageStream> images;
    // Rate at which the images are sent, that is the requested one or the maximum one
    double fps{0.0};
};

struct IntrinsicsReply
{
    StatusCode status{StatusCode::Ok};
    CameraIntrinsics intrinsics;
};

struct FrameNamesReply
{
    StatusCode status{StatusCode::Ok};
    std::unordered_map<std::string, std::string> frameNames;
};

struct ExtrinsicsReply
{
    StatusCode status{StatusCode::Ok};
    ImagesExtrinsics extrinsics;
};

std::string encode(const ConfigureRequest& request);
bool decode(const std::string& payload, ConfigureRequest& request);
std::string encode(const ConfigureReply& reply);
bool decode(const std::string& payload, ConfigureReply& reply);

std::string encodeIntrinsicsRequest(const std::string& imageName);
bool decodeIntrinsicsRequest(const std::string& payload, std::string& imageName);
std::string encode(const IntrinsicsReply& reply);
bool decode(const std::string& payload, IntrinsicsReply& reply);

std::string encode(const FrameNamesReply& reply);
bool decode(const std::string& payload, FrameNamesReply& reply);

std::string encodeExtrinsicsRequest(const std::string& referenceFrameName);
bool decodeExtrinsicsRequest(const std::string& payload, std::string& referenceFrameName);
std::string encode(const ExtrinsicsReply& reply);
bool decode(const std::string& payload, ExtrinsicsReply& reply);

/**
 * Binary payload of a data track frame with a DEPTH16 image: a little-endian header with the
 * sequence number of the stamp (32 bit), its time in microseconds (64 bit), `width` and `height`
 * (32 bit each), followed by the pixels compressed without loss with RVL (Wilson, "Fast Lossless
 * Depth Image Compression", 2017).
 *
 * The pixels are read in row-major order, and they are split into runs of zeros (pixels without a
 * measurement) and runs of non-zero pixels. The stream is a sequence of nibbles (4 bits, two for
 * each byte, the first one in the low half), made of variable-length integers: each nibble has 3
 * bits of the value, from the least significant, and the high bit is set if another nibble
 * follows. For each pair of runs, it has the number of zeros, the number of non-zero pixels, and
 * for each of the latter the zigzag coding of the difference from the previous non-zero pixel (0 at
 * the start of the image, and it is kept across the runs of zeros).
 *
 * @param expectedSize If not empty, the decoding fails if the image has another size.
 */
std::vector<std::uint8_t> encodeDepthFrame(const Stamp& stamp, const cv::Mat& depth);
bool decodeDepthFrame(const std::vector<std::uint8_t>& payload,
                      Stamp& stamp,
                      cv::Mat& depth,
                      const cv::Size& expectedSize = {});

} // namespace dinrail::multipleimages_livekit

#endif // DINRAIL_MULTIPLEIMAGES_LIVEKIT_PROTOCOL_H
