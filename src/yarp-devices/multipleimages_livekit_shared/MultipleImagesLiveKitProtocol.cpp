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

// Sequence number, width, height, start and count (32 bit each) and the time (64 bit)
constexpr std::size_t kDepthChunkHeaderSize = 5 * sizeof(std::uint32_t) + sizeof(std::uint64_t);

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

void putU64(std::vector<std::uint8_t>& out, std::uint64_t value)
{
    putU32(out, static_cast<std::uint32_t>(value & 0xFFFFFFFFU));
    putU32(out, static_cast<std::uint32_t>(value >> 32));
}

std::uint64_t getU64(const std::uint8_t* in)
{
    return std::uint64_t{getU32(in)} | (std::uint64_t{getU32(in + 4)} << 32);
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

std::string groupStreamName(const std::string& group)
{
    return "group/" + group;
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
            entry["pack_range_mm"] = image.packRangeMm;
            entry["pack_step_mm"] = image.packStepMm;
        }
        if (!image.codec.empty())
        {
            entry["codec"] = image.codec;
        }
        if (!image.group.empty())
        {
            entry["group"] = image.group;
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
            image.packRangeMm = get<double>(entry, "pack_range_mm").value_or(0.0);
            image.packStepMm = get<double>(entry, "pack_step_mm").value_or(0.0);
            image.codec = get<std::string>(entry, "codec").value_or("");
            image.group = get<std::string>(entry, "group").value_or("");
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
                          {"track", image.track},
                          {"render", image.render},
                          {"pack_range_mm", image.packRangeMm},
                          {"pack_step_mm", image.packStepMm},
                          {"codec", image.codec},
                          {"group", image.group},
                          {"x", image.x},
                          {"y", image.y},
                          {"frame_width", image.frameWidth},
                          {"frame_height", image.frameHeight}});
    }
    return json{{"version", kProtocolVersion},
                {"status", static_cast<int>(reply.status)},
                {"message", reply.message},
                {"fps", reply.fps},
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
            const auto fps = get<double>(j, "fps");
            if (!fps || !j.contains("images") || !j["images"].is_array())
            {
                return false;
            }
            decoded.fps = *fps;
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
                image.render = get<std::string>(entry, "render").value_or("");
                image.packRangeMm = get<double>(entry, "pack_range_mm").value_or(0.0);
                image.packStepMm = get<double>(entry, "pack_step_mm").value_or(0.0);
                image.codec = get<std::string>(entry, "codec").value_or("");
                image.group = get<std::string>(entry, "group").value_or("");
                // Without the size of the stream, the image is the whole stream
                const auto x = get<int>(entry, "x").value_or(0);
                const auto y = get<int>(entry, "y").value_or(0);
                int frameWidth = get<int>(entry, "frame_width").value_or(0);
                int frameHeight = get<int>(entry, "frame_height").value_or(0);
                frameWidth = frameWidth != 0 ? frameWidth : image.width;
                frameHeight = frameHeight != 0 ? frameHeight : image.height;
                if (x < 0 || y < 0 || x + image.width > frameWidth
                    || y + image.height > frameHeight)
                {
                    return false;
                }
                image.x = x;
                image.y = y;
                image.frameWidth = frameWidth;
                image.frameHeight = frameHeight;
                decoded.images.push_back(std::move(image));
            }
        }
        reply = std::move(decoded);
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

// Number of nibbles of a variable-length integer
std::size_t vleLength(std::uint32_t value)
{
    std::size_t length = 1;
    while (value >= 8)
    {
        value >>= 3;
        ++length;
    }
    return length;
}

} // namespace

// The pixels are compressed with RVL (Wilson, "Fast Lossless Depth Image Compression", 2017): runs
// of pixels without a measurement (zero) alternate with runs of pixels with a measurement, that
// are coded as the difference from the previous one. The image is split in segments of
// consecutive pixels, that are compressed independently so that each of them fits in a chunk.
std::vector<std::vector<std::uint8_t>>
encodeDepthChunks(const Stamp& stamp, const cv::Mat& image, std::size_t maxChunkSize)
{
    std::vector<std::vector<std::uint8_t>> chunks;
    // At least a pixel, with the 8 nibbles that it needs in the worst case, must fit in a chunk
    if (image.type() != CV_16UC1 || image.empty() || maxChunkSize < kDepthChunkHeaderSize + 4)
    {
        return chunks;
    }
    const cv::Mat depth = image.isContinuous() ? image : image.clone();
    const auto* pixels = depth.ptr<std::uint16_t>(0);
    const std::size_t total = static_cast<std::size_t>(depth.cols) * depth.rows;
    // Available nibbles for the compressed pixels of a chunk
    const std::size_t budget = 2 * (maxChunkSize - kDepthChunkHeaderSize);

    // A segment is a sequence of pairs, each one with a run of zeros and a run of coded pixels
    struct Pair
    {
        std::uint32_t zeros{0};
        std::size_t firstCode{0};
        std::size_t codeCount{0};
    };
    std::vector<std::uint32_t> codes;
    std::vector<Pair> pairs;

    std::size_t start = 0;
    while (start < total)
    {
        codes.clear();
        pairs.assign(1, Pair{});
        std::size_t committed = 0; // nibbles of the pairs that are complete
        std::size_t codeNibbles = 0; // nibbles of the codes of the last pair
        std::int32_t previous = 0;

        std::size_t index = start;
        for (; index < total; ++index)
        {
            const std::uint16_t value = pixels[index];
            const Pair& pair = pairs.back();
            const std::uint32_t code = value == 0 ? 0 : zigzag(std::int32_t{value} - previous);
            const bool closesPair = value == 0 && pair.codeCount > 0;

            // The size of the segment if this pixel is added
            std::size_t size = committed;
            if (closesPair)
            {
                size += vleLength(pair.zeros) + vleLength(pair.codeCount) + codeNibbles
                        + vleLength(1) + vleLength(0);
            } else if (value == 0)
            {
                size += vleLength(pair.zeros + 1) + vleLength(0);
            } else
            {
                size += vleLength(pair.zeros) + vleLength(pair.codeCount + 1) + codeNibbles
                        + vleLength(code);
            }
            if (size > budget && index > start)
            {
                break;
            }

            if (closesPair)
            {
                committed += vleLength(pair.zeros) + vleLength(pair.codeCount) + codeNibbles;
                codeNibbles = 0;
                pairs.push_back(Pair{1, codes.size(), 0});
            } else if (value == 0)
            {
                ++pairs.back().zeros;
            } else
            {
                codes.push_back(code);
                ++pairs.back().codeCount;
                codeNibbles += vleLength(code);
                previous = value;
            }
        }

        std::vector<std::uint8_t> chunk;
        chunk.reserve(std::min(maxChunkSize, 2 * total + kDepthChunkHeaderSize + 16));
        putU32(chunk, static_cast<std::uint32_t>(stamp.sequenceNumber));
        putU64(chunk, stampTimeUs(stamp));
        putU32(chunk, static_cast<std::uint32_t>(depth.cols));
        putU32(chunk, static_cast<std::uint32_t>(depth.rows));
        putU32(chunk, static_cast<std::uint32_t>(start));
        putU32(chunk, static_cast<std::uint32_t>(index - start));
        NibbleWriter writer(chunk);
        for (const Pair& pair : pairs)
        {
            writer.writeVle(pair.zeros);
            writer.writeVle(static_cast<std::uint32_t>(pair.codeCount));
            for (std::size_t i = 0; i < pair.codeCount; ++i)
            {
                writer.writeVle(codes[pair.firstCode + i]);
            }
        }
        chunks.push_back(std::move(chunk));
        start = index;
    }
    return chunks;
}

bool readDepthChunkHeader(const std::vector<std::uint8_t>& payload, DepthChunk& chunk)
{
    if (payload.size() < kDepthChunkHeaderSize)
    {
        return false;
    }
    const std::uint8_t* in = payload.data();
    const std::uint32_t sequenceNumber = getU32(in);
    const std::uint64_t timeUs = getU64(in + 4);
    DepthChunk header;
    header.width = getU32(in + 12);
    header.height = getU32(in + 16);
    header.start = getU32(in + 20);
    header.count = getU32(in + 24);
    const std::uint64_t pixels = std::uint64_t{header.width} * header.height;
    // The time is far beyond any real one, and small enough to be converted to nanoseconds
    if (timeUs > (std::uint64_t{1} << 53) || header.width == 0 || header.height == 0
        || pixels > kMaxDepthPixels || header.count == 0 || header.start >= pixels
        || header.count > pixels - header.start)
    {
        return false;
    }
    header.stamp = stampFromWire(static_cast<std::int32_t>(sequenceNumber), timeUs);
    chunk = header;
    return true;
}

bool decodeDepthChunkPixels(const std::vector<std::uint8_t>& payload,
                            const DepthChunk& chunk,
                            std::uint16_t* out)
{
    if (payload.size() < kDepthChunkHeaderSize)
    {
        return false;
    }
    std::fill(out, out + chunk.count, std::uint16_t{0});
    NibbleReader reader(payload.data() + kDepthChunkHeaderSize,
                        payload.size() - kDepthChunkHeaderSize);
    std::int32_t previous = 0;
    std::uint64_t position = 0;
    while (position < chunk.count)
    {
        std::uint32_t zeros = 0;
        std::uint32_t values = 0;
        if (!reader.readVle(zeros) || zeros > chunk.count - position)
        {
            return false;
        }
        position += zeros;
        if (!reader.readVle(values) || values > chunk.count - position)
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
    return true;
}

} // namespace dinrail::multipleimages_livekit
