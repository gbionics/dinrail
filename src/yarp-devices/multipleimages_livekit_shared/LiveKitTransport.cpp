// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "LiveKitTransport.h"

#include <algorithm>
#include <cctype>

namespace dinrail::livekit_transport
{

std::optional<VideoCodec> videoCodecFromString(const std::string& name)
{
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    for (const VideoCodec codec :
         {VideoCodec::VP8, VideoCodec::VP9, VideoCodec::H264, VideoCodec::H265, VideoCodec::AV1})
    {
        if (lower == videoCodecToString(codec))
        {
            return codec;
        }
    }
    return std::nullopt;
}

std::string videoCodecToString(VideoCodec codec)
{
    switch (codec)
    {
    case VideoCodec::VP8:
        return "vp8";
    case VideoCodec::VP9:
        return "vp9";
    case VideoCodec::H264:
        return "h264";
    case VideoCodec::H265:
        return "h265";
    case VideoCodec::AV1:
        return "av1";
    case VideoCodec::Default:
        break;
    }
    return "";
}

IVideoTrackPublisher::~IVideoTrackPublisher() = default;
IDataTrackPublisher::~IDataTrackPublisher() = default;
IRoom::~IRoom() = default;

} // namespace dinrail::livekit_transport
