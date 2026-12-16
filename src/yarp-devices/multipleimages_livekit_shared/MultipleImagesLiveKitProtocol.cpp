// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "MultipleImagesLiveKitProtocol.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <optional>

namespace dinrail::multipleimages_livekit
{

namespace
{

using json = nlohmann::json;

constexpr std::size_t kDepthHeaderSize = 3 * sizeof(std::uint32_t);
constexpr std::uint64_t kMaxDepthPixels = std::uint64_t{1} << 24;

json toJson(const Stamp& stamp)
{
    return json::array({stamp.time.count(), stamp.sequenceNumber});
}

bool fromJson(const json& j, Stamp& stamp)
{
    if (!j.is_array() || j.size() != 2 || !j[0].is_number_integer() || !j[1].is_number_integer())
    {
        return false;
    }
    stamp.time = std::chrono::nanoseconds(j[0].get<std::int64_t>());
    stamp.sequenceNumber = j[1].get<std::int32_t>();
    return true;
}

bool statusFromJson(const json& j, StatusCode& status)
{
    if (!j.is_number_integer())
    {
        return false;
    }
    const int code = j.get<int>();
    if (code < static_cast<int>(StatusCode::Ok)
        || code > static_cast<int>(StatusCode::Unauthenticated))
    {
        return false;
    }
    status = static_cast<StatusCode>(code);
    return true;
}

const char* formatToString(ImageFormat format)
{
    switch (format)
    {
    case ImageFormat::BGR8:
        return "bgr8";
    case ImageFormat::BGRA8:
        return "bgra8";
    case ImageFormat::DEPTH16:
        return "depth16";
    }
    return "";
}

bool formatFromString(const std::string& text, ImageFormat& format)
{
    for (const ImageFormat candidate :
         {ImageFormat::BGR8, ImageFormat::BGRA8, ImageFormat::DEPTH16})
    {
        if (text == formatToString(candidate))
        {
            format = candidate;
            return true;
        }
    }
    return false;
}

template <class T> std::optional<T> get(const json& j, const char* key)
{
    const auto it = j.find(key);
    if (it == j.end())
    {
        return std::nullopt;
    }
    try
    {
        return it->get<T>();
    } catch (const json::exception&)
    {
        return std::nullopt;
    }
}

// Run a decoding function, treating any JSON error as a decoding failure.
template <class F> bool parse(const std::string& payload, F&& decoder)
{
    try
    {
        const json j = json::parse(payload);
        return j.is_object() && decoder(j);
    } catch (const json::exception&)
    {
        return false;
    }
}

void putU32(std::vector<std::uint8_t>& out, std::uint32_t value)
{
    for (int i = 0; i < 4; ++i)
    {
        out.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFFU));
    }
}

std::uint32_t getU32(const std::uint8_t* in)
{
    return static_cast<std::uint32_t>(in[0]) | (static_cast<std::uint32_t>(in[1]) << 8)
           | (static_cast<std::uint32_t>(in[2]) << 16) | (static_cast<std::uint32_t>(in[3]) << 24);
}

} // namespace

std::string videoTrackName(const std::string& clientIdentity, const std::string& imageName)
{
    return clientIdentity + "/" + imageName;
}

std::optional<int> peekVersion(const std::string& payload)
{
    std::optional<int> version;
    parse(payload, [&](const json& j) {
        version = get<int>(j, "version");
        return true;
    });
    return version;
}

std::string depthTrackName(const std::string& clientIdentity, const std::string& imageName)
{
    return clientIdentity + "/" + imageName + "/depth";
}

std::string stampTrackName(const std::string& clientIdentity)
{
    return clientIdentity + "/stamps";
}

std::string encode(const ConfigureRequest& request)
{
    json images = json::array();
    for (const ImageRequest& image : request.images)
    {
        json entry{{"name", image.name}, {"width", image.width}, {"height", image.height}};
        if (!image.render.empty())
        {
            entry["render"] = image.render;
            entry["range_min"] = image.rangeMin;
            entry["range_max"] = image.rangeMax;
        }
        images.push_back(std::move(entry));
    }
    return json{{"version", kProtocolVersion}, {"fps", request.fps}, {"images", images}}.dump();
}

bool decode(const std::string& payload, ConfigureRequest& request)
{
    return parse(payload, [&](const json& j) {
        if (get<int>(j, "version") != kProtocolVersion || !j.contains("images")
            || !j["images"].is_array())
        {
            return false;
        }
        ConfigureRequest decoded;
        decoded.fps = get<double>(j, "fps").value_or(0.0);
        for (const json& entry : j["images"])
        {
            const auto name = get<std::string>(entry, "name");
            const auto width = get<int>(entry, "width");
            const auto height = get<int>(entry, "height");
            if (!name || !width || !height)
            {
                return false;
            }
            ImageRequest image{*name, *width, *height};
            image.render = get<std::string>(entry, "render").value_or("");
            image.rangeMin = get<double>(entry, "range_min").value_or(0.0);
            image.rangeMax = get<double>(entry, "range_max").value_or(0.0);
            decoded.images.push_back(std::move(image));
        }
        request = std::move(decoded);
        return true;
    });
}

std::string encode(const ConfigureReply& reply)
{
    json images = json::array();
    for (const ImageStream& image : reply.images)
    {
        images.push_back({{"name", image.name},
                          {"format", formatToString(image.format)},
                          {"width", image.width},
                          {"height", image.height},
                          {"track", image.track}});
    }
    return json{{"version", kProtocolVersion},
                {"status", static_cast<int>(reply.status)},
                {"message", reply.message},
                {"stamp_track", reply.stampTrack},
                {"images", images}}
        .dump();
}

bool decode(const std::string& payload, ConfigureReply& reply)
{
    return parse(payload, [&](const json& j) {
        ConfigureReply decoded;
        if (get<int>(j, "version") != kProtocolVersion || !j.contains("status")
            || !statusFromJson(j["status"], decoded.status))
        {
            return false;
        }
        decoded.message = get<std::string>(j, "message").value_or("");
        if (decoded.status == StatusCode::Ok)
        {
            const auto stampTrack = get<std::string>(j, "stamp_track");
            if (!stampTrack || !j.contains("images") || !j["images"].is_array())
            {
                return false;
            }
            decoded.stampTrack = *stampTrack;
            for (const json& entry : j["images"])
            {
                ImageStream image;
                const auto name = get<std::string>(entry, "name");
                const auto format = get<std::string>(entry, "format");
                const auto width = get<int>(entry, "width");
                const auto height = get<int>(entry, "height");
                const auto track = get<std::string>(entry, "track");
                if (!name || !format || !width || !height || !track
                    || !formatFromString(*format, image.format))
                {
                    return false;
                }
                image.name = *name;
                image.width = *width;
                image.height = *height;
                image.track = *track;
                decoded.images.push_back(std::move(image));
            }
        }
        reply = std::move(decoded);
        return true;
    });
}

std::string encode(const StampMessage& message)
{
    json images = json::array();
    for (const StampMessage::Image& image : message.images)
    {
        images.push_back(
            {{"name", image.name}, {"frame_id", image.frameId}, {"stamp", toJson(image.stamp)}});
    }
    return json{{"set", toJson(message.setStamp)}, {"images", images}}.dump();
}

bool decode(const std::string& payload, StampMessage& message)
{
    return parse(payload, [&](const json& j) {
        StampMessage decoded;
        if (!j.contains("set") || !fromJson(j["set"], decoded.setStamp) || !j.contains("images")
            || !j["images"].is_array())
        {
            return false;
        }
        for (const json& entry : j["images"])
        {
            StampMessage::Image image;
            const auto name = get<std::string>(entry, "name");
            const auto frameId = get<std::uint32_t>(entry, "frame_id");
            if (!name || !frameId || !entry.contains("stamp")
                || !fromJson(entry["stamp"], image.stamp))
            {
                return false;
            }
            image.name = *name;
            image.frameId = *frameId;
            decoded.images.push_back(std::move(image));
        }
        message = std::move(decoded);
        return true;
    });
}

std::string encodeIntrinsicsRequest(const std::string& imageName)
{
    return json{{"image", imageName}}.dump();
}

bool decodeIntrinsicsRequest(const std::string& payload, std::string& imageName)
{
    return parse(payload, [&](const json& j) {
        const auto name = get<std::string>(j, "image");
        if (!name)
        {
            return false;
        }
        imageName = *name;
        return true;
    });
}

std::string encode(const IntrinsicsReply& reply)
{
    json j{{"status", static_cast<int>(reply.status)}};
    if (reply.status == StatusCode::Ok)
    {
        const CameraIntrinsics& intrinsics = reply.intrinsics;
        j["camera_matrix"]
            = std::vector<double>(intrinsics.cameraMatrix.val, intrinsics.cameraMatrix.val + 9);
        if (intrinsics.distortionModel)
        {
            j["distortion_model"] = *intrinsics.distortionModel;
        }
        if (intrinsics.distortionCoefficients)
        {
            j["distortion_coefficients"] = *intrinsics.distortionCoefficients;
        }
    }
    return j.dump();
}

bool decode(const std::string& payload, IntrinsicsReply& reply)
{
    return parse(payload, [&](const json& j) {
        IntrinsicsReply decoded;
        if (!j.contains("status") || !statusFromJson(j["status"], decoded.status))
        {
            return false;
        }
        if (decoded.status == StatusCode::Ok)
        {
            const auto matrix = get<std::vector<double>>(j, "camera_matrix");
            if (!matrix || matrix->size() != 9)
            {
                return false;
            }
            std::copy(matrix->begin(), matrix->end(), decoded.intrinsics.cameraMatrix.val);
            decoded.intrinsics.distortionModel = get<std::string>(j, "distortion_model");
            decoded.intrinsics.distortionCoefficients
                = get<std::vector<double>>(j, "distortion_coefficients");
        }
        reply = std::move(decoded);
        return true;
    });
}

std::string encode(const FrameNamesReply& reply)
{
    json j{{"status", static_cast<int>(reply.status)}};
    if (reply.status == StatusCode::Ok)
    {
        j["frame_names"] = reply.frameNames;
    }
    return j.dump();
}

bool decode(const std::string& payload, FrameNamesReply& reply)
{
    return parse(payload, [&](const json& j) {
        FrameNamesReply decoded;
        if (!j.contains("status") || !statusFromJson(j["status"], decoded.status))
        {
            return false;
        }
        if (decoded.status == StatusCode::Ok)
        {
            const auto names = get<std::unordered_map<std::string, std::string>>(j, "frame_names");
            if (!names)
            {
                return false;
            }
            decoded.frameNames = *names;
        }
        reply = std::move(decoded);
        return true;
    });
}

std::string encodeExtrinsicsRequest(const std::string& referenceFrameName)
{
    return json{{"reference_frame", referenceFrameName}}.dump();
}

bool decodeExtrinsicsRequest(const std::string& payload, std::string& referenceFrameName)
{
    return parse(payload, [&](const json& j) {
        const auto name = get<std::string>(j, "reference_frame");
        if (!name)
        {
            return false;
        }
        referenceFrameName = *name;
        return true;
    });
}

std::string encode(const ExtrinsicsReply& reply)
{
    json j{{"status", static_cast<int>(reply.status)}};
    if (reply.status == StatusCode::Ok)
    {
        json transforms = json::object();
        for (const auto& [name, transform] : reply.extrinsics.transforms)
        {
            transforms[name] = std::vector<double>(transform.val, transform.val + 16);
        }
        j["stamp"] = toJson(reply.extrinsics.stamp);
        j["transforms"] = transforms;
    }
    return j.dump();
}

bool decode(const std::string& payload, ExtrinsicsReply& reply)
{
    return parse(payload, [&](const json& j) {
        ExtrinsicsReply decoded;
        if (!j.contains("status") || !statusFromJson(j["status"], decoded.status))
        {
            return false;
        }
        if (decoded.status == StatusCode::Ok)
        {
            const auto transforms
                = get<std::unordered_map<std::string, std::vector<double>>>(j, "transforms");
            if (!transforms || !j.contains("stamp")
                || !fromJson(j["stamp"], decoded.extrinsics.stamp))
            {
                return false;
            }
            for (const auto& [name, values] : *transforms)
            {
                if (values.size() != 16)
                {
                    return false;
                }
                cv::Matx44d transform;
                std::copy(values.begin(), values.end(), transform.val);
                decoded.extrinsics.transforms.emplace(name, transform);
            }
        }
        reply = std::move(decoded);
        return true;
    });
}

namespace
{

// Writes 4-bit values, two for each byte, the first one in the low half.
class NibbleWriter
{
public:
    explicit NibbleWriter(std::vector<std::uint8_t>& bytes)
        : m_bytes(bytes)
    {
    }

    // Variable length: 3 bits of the value in each nibble, the high bit tells that another follows.
    void writeVle(std::uint32_t value)
    {
        do
        {
            std::uint8_t nibble = value & 0x7U;
            value >>= 3;
            if (value != 0)
            {
                nibble |= 0x8U;
            }
            write(nibble);
        } while (value != 0);
    }

private:
    void write(std::uint8_t nibble)
    {
        if (m_high)
        {
            m_bytes.back() |= static_cast<std::uint8_t>(nibble << 4);
        } else
        {
            m_bytes.push_back(nibble);
        }
        m_high = !m_high;
    }

    std::vector<std::uint8_t>& m_bytes;
    bool m_high{false};
};

class NibbleReader
{
public:
    NibbleReader(const std::uint8_t* bytes, std::size_t size)
        : m_bytes(bytes)
        , m_nibbles(2 * size)
    {
    }

    bool readVle(std::uint32_t& value)
    {
        value = 0;
        // At most 10 nibbles, that is 30 bits, far more than the 17 needed for 16-bit pixels.
        for (unsigned shift = 0; shift <= 27; shift += 3)
        {
            if (m_position >= m_nibbles)
            {
                return false;
            }
            const std::uint8_t byte = m_bytes[m_position / 2];
            const std::uint8_t nibble = (m_position % 2 == 0) ? (byte & 0xFU) : (byte >> 4);
            ++m_position;
            value |= static_cast<std::uint32_t>(nibble & 0x7U) << shift;
            if ((nibble & 0x8U) == 0)
            {
                return true;
            }
        }
        return false;
    }

private:
    const std::uint8_t* m_bytes;
    std::size_t m_nibbles;
    std::size_t m_position{0};
};

std::uint32_t zigzag(std::int32_t value)
{
    return (static_cast<std::uint32_t>(value) << 1) ^ static_cast<std::uint32_t>(value >> 31);
}

std::int32_t unzigzag(std::uint32_t value)
{
    return static_cast<std::int32_t>(value >> 1) ^ -static_cast<std::int32_t>(value & 1U);
}

} // namespace

// The pixels are compressed with RVL (Wilson, "Fast Lossless Depth Image Compression", 2017): runs
// of pixels without a measurement (zero) alternate with runs of pixels with a measurement, that
// are coded as the difference from the previous one.
std::vector<std::uint8_t> encodeDepthFrame(std::uint32_t frameId, const cv::Mat& depth)
{
    std::vector<std::uint8_t> payload;
    if (depth.type() != CV_16UC1 || depth.empty())
    {
        return payload;
    }
    const int width = depth.cols;
    const int height = depth.rows;
    payload.reserve(kDepthHeaderSize + static_cast<std::size_t>(width) * height / 2);
    putU32(payload, frameId);
    putU32(payload, static_cast<std::uint32_t>(width));
    putU32(payload, static_cast<std::uint32_t>(height));

    NibbleWriter writer(payload);
    std::int32_t previous = 0;
    const auto at = [&](std::size_t index) {
        return depth.ptr<std::uint16_t>(static_cast<int>(index / width))[index % width];
    };
    const std::size_t total = static_cast<std::size_t>(width) * height;
    std::size_t index = 0;
    while (index < total)
    {
        std::uint32_t zeros = 0;
        while (index < total && at(index) == 0)
        {
            ++zeros;
            ++index;
        }
        const std::size_t runStart = index;
        while (index < total && at(index) != 0)
        {
            ++index;
        }
        writer.writeVle(zeros);
        writer.writeVle(static_cast<std::uint32_t>(index - runStart));
        for (std::size_t i = runStart; i < index; ++i)
        {
            const std::int32_t value = at(i);
            writer.writeVle(zigzag(value - previous));
            previous = value;
        }
    }
    return payload;
}

bool decodeDepthFrame(const std::vector<std::uint8_t>& payload,
                      std::uint32_t& frameId,
                      cv::Mat& depth,
                      const cv::Size& expectedSize)
{
    if (payload.size() < kDepthHeaderSize)
    {
        return false;
    }
    const std::uint32_t id = getU32(payload.data());
    const std::uint32_t width = getU32(payload.data() + 4);
    const std::uint32_t height = getU32(payload.data() + 8);
    const std::uint64_t pixels = std::uint64_t{width} * height;
    if (width == 0 || height == 0 || pixels > kMaxDepthPixels)
    {
        return false;
    }
    // The size is checked before allocating the image, as a few bytes can describe a large one
    if (!expectedSize.empty()
        && (width != static_cast<std::uint32_t>(expectedSize.width)
            || height != static_cast<std::uint32_t>(expectedSize.height)))
    {
        return false;
    }

    cv::Mat decoded(static_cast<int>(height), static_cast<int>(width), CV_16UC1, cv::Scalar(0));
    auto* out = decoded.ptr<std::uint16_t>(0);
    NibbleReader reader(payload.data() + kDepthHeaderSize, payload.size() - kDepthHeaderSize);
    std::int32_t previous = 0;
    std::uint64_t position = 0;
    while (position < pixels)
    {
        std::uint32_t zeros = 0;
        std::uint32_t values = 0;
        if (!reader.readVle(zeros) || zeros > pixels - position)
        {
            return false;
        }
        position += zeros;
        if (!reader.readVle(values) || values > pixels - position)
        {
            return false;
        }
        for (std::uint32_t i = 0; i < values; ++i, ++position)
        {
            std::uint32_t code = 0;
            if (!reader.readVle(code))
            {
                return false;
            }
            previous += unzigzag(code);
            if (previous < 1 || previous > std::numeric_limits<std::uint16_t>::max())
            {
                return false;
            }
            out[position] = static_cast<std::uint16_t>(previous);
        }
    }
    depth = std::move(decoded);
    frameId = id;
    return true;
}

} // namespace dinrail::multipleimages_livekit
