// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_MOCK_LIVEKIT_H
#define DINRAIL_MOCK_LIVEKIT_H

#include "LiveKitTransport.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace mock
{

class MockRoom;

struct TrackInfo
{
    std::string owner;
    std::string name;
    std::string sid;
    bool video{false};
};

/**
 * In-memory replacement of a LiveKit server, shared by the rooms of the participants.
 *
 * Frames and RPCs are delivered synchronously, but without holding any lock while calling into
 * the devices, as the real SDK does not hold any either.
 */
class MockHub
{
public:
    std::string roomName{"test_room"};

    void add(MockRoom* room)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_rooms.push_back(room);
    }

    void remove(MockRoom* room)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_rooms.erase(std::remove(m_rooms.begin(), m_rooms.end(), room), m_rooms.end());
    }

    std::vector<MockRoom*> rooms() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_rooms;
    }

    void recordToken(const std::string& identity, const std::string& token)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_tokens[identity] = token;
    }

    /** Token used by the participant to connect, empty if it never did. */
    std::string tokenOf(const std::string& identity) const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_tokens.find(identity);
        return it == m_tokens.end() ? std::string() : it->second;
    }

    void recordBitrate(const std::string& track, int kbps)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_bitrates[track] = kbps;
    }

    /** Bitrate in kbps that was requested to publish the video track "<owner>/<name>". */
    int bitrateOf(const std::string& track) const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_bitrates.find(track);
        return it == m_bitrates.end() ? -1 : it->second;
    }

    void recordCodec(const std::string& track, dinrail::livekit_transport::VideoCodec codec)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_codecs[track] = codec;
    }

    /** Codec that was requested to publish the video track "<owner>/<name>". */
    dinrail::livekit_transport::VideoCodec codecOf(const std::string& track) const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_codecs.find(track);
        return it == m_codecs.end() ? dinrail::livekit_transport::VideoCodec::Default : it->second;
    }

    std::string registerTrack(const std::string& owner, const std::string& name, bool video)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const std::string sid = "TR_" + std::to_string(++m_counter);
        m_tracks.push_back({owner, name, sid, video});
        return sid;
    }

    void unregisterTrack(const std::string& sid)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_tracks.erase(std::remove_if(m_tracks.begin(),
                                      m_tracks.end(),
                                      [&](const TrackInfo& track) { return track.sid == sid; }),
                       m_tracks.end());
    }

    std::vector<TrackInfo> tracks() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_tracks;
    }

    /** Names of the tracks, to check what is published. */
    std::vector<std::string> trackNames() const
    {
        std::vector<std::string> names;
        for (const TrackInfo& track : tracks())
        {
            names.push_back(track.name);
        }
        std::sort(names.begin(), names.end());
        return names;
    }

private:
    mutable std::mutex m_mutex;
    std::vector<MockRoom*> m_rooms;
    std::vector<TrackInfo> m_tracks;
    std::map<std::string, std::string> m_tokens;
    std::map<std::string, int> m_bitrates;
    std::map<std::string, dinrail::livekit_transport::VideoCodec> m_codecs;
    int m_counter{0};
};

class MockRoom final : public dinrail::livekit_transport::IRoom
{
public:
    using FrameMetadata = dinrail::livekit_transport::FrameMetadata;

    MockRoom(MockHub& hub, std::string identity)
        : m_hub(hub)
        , m_identity(std::move(identity))
    {
    }

    ~MockRoom() override
    {
        disconnect();
    }

    bool connect(const std::string&,
                 const std::string& token,
                 dinrail::livekit_transport::RoomEvents events) override
    {
        m_hub.recordToken(m_identity, token);
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_events = std::move(events);
        }
        m_hub.add(this);
        m_connected = true;
        for (MockRoom* other : m_hub.rooms())
        {
            if (other != this)
            {
                other->notifyParticipant(m_identity, true);
            }
        }
        return true;
    }

    void disconnect() override
    {
        if (!m_connected)
        {
            return;
        }
        m_connected = false;
        m_hub.remove(this);
        for (MockRoom* other : m_hub.rooms())
        {
            other->notifyParticipant(m_identity, false);
        }
    }

    /** Simulate a temporary connection loss of this participant that was then recovered. */
    void simulateReconnection()
    {
        std::function<void()> callback;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            callback = m_events.reconnected;
        }
        if (callback)
        {
            callback();
        }
    }

    std::string roomName() const override
    {
        return m_hub.roomName;
    }

    std::string localIdentity() const override
    {
        return m_identity;
    }

    std::unique_ptr<dinrail::livekit_transport::IVideoTrackPublisher>
    publishVideoTrack(const std::string& name,
                      int width,
                      int height,
                      double,
                      int kbps = 0,
                      dinrail::livekit_transport::VideoCodec codec
                      = dinrail::livekit_transport::VideoCodec::Default) override
    {
        m_hub.recordBitrate(m_identity + "/" + name, kbps);
        m_hub.recordCodec(m_identity + "/" + name, codec);
        return std::make_unique<VideoPublisher>(*this, name, width, height);
    }

    std::unique_ptr<dinrail::livekit_transport::IDataTrackPublisher>
    publishDataTrack(const std::string& name, const std::string&) override
    {
        return std::make_unique<DataPublisher>(*this, name);
    }

    void registerRpcHandler(const std::string& method,
                            dinrail::livekit_transport::RpcHandler handler) override
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_rpcHandlers[method] = std::move(handler);
    }

    bool performRpc(const std::string& destinationIdentity,
                    const std::string& method,
                    const std::string& payload,
                    std::chrono::milliseconds,
                    std::string& response) override
    {
        for (MockRoom* other : m_hub.rooms())
        {
            if (other->m_identity != destinationIdentity)
            {
                continue;
            }
            dinrail::livekit_transport::RpcHandler handler;
            {
                std::lock_guard<std::mutex> lock(other->m_mutex);
                const auto it = other->m_rpcHandlers.find(method);
                if (it == other->m_rpcHandlers.end())
                {
                    return false;
                }
                handler = it->second;
            }
            try
            {
                response = handler(m_identity, payload);
                return true;
            } catch (const std::exception&)
            {
                return false;
            }
        }
        return false;
    }

    void subscribeVideo(const std::string& publisherIdentity,
                        const std::string& trackName,
                        dinrail::livekit_transport::VideoFrameHandler handler) override
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_videoHandlers[{publisherIdentity, trackName}] = std::move(handler);
    }

    void subscribeI420(const std::string& publisherIdentity,
                       const std::string& trackName,
                       dinrail::livekit_transport::I420FrameHandler handler) override
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_i420Handlers[{publisherIdentity, trackName}] = std::move(handler);
    }

    void subscribeData(const std::string& publisherIdentity,
                       const std::string& trackName,
                       dinrail::livekit_transport::DataFrameHandler handler) override
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_dataHandlers[{publisherIdentity, trackName}] = std::move(handler);
    }

    void unsubscribeAll() override
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_videoHandlers.clear();
        m_i420Handlers.clear();
        m_dataHandlers.clear();
    }

private:
    class VideoPublisher final : public dinrail::livekit_transport::IVideoTrackPublisher
    {
    public:
        VideoPublisher(MockRoom& room, std::string name, int width, int height)
            : m_room(room)
            , m_name(std::move(name))
            , m_width(width)
            , m_height(height)
            , m_sid(room.m_hub.registerTrack(room.m_identity, m_name, true))
        {
        }

        ~VideoPublisher() override
        {
            m_room.m_hub.unregisterTrack(m_sid);
        }

        std::string sid() const
        {
            return m_sid;
        }

        bool pushFrame(const std::uint8_t* rgba,
                       int width,
                       int height,
                       const FrameMetadata& metadata) override
        {
            if (width != m_width || height != m_height)
            {
                return false;
            }
            m_room.deliverVideo(m_name, rgba, width, height, metadata);
            return true;
        }

        bool pushI420(const std::uint8_t* y,
                      const std::uint8_t* u,
                      const std::uint8_t* v,
                      int width,
                      int height,
                      const FrameMetadata& metadata) override
        {
            if (width != m_width || height != m_height)
            {
                return false;
            }
            m_room.deliverI420(m_name, y, u, v, width, height, metadata);
            return true;
        }

    private:
        MockRoom& m_room;
        std::string m_name;
        int m_width;
        int m_height;
        std::string m_sid;
    };

    class DataPublisher final : public dinrail::livekit_transport::IDataTrackPublisher
    {
    public:
        DataPublisher(MockRoom& room, std::string name)
            : m_room(room)
            , m_name(std::move(name))
            , m_sid(room.m_hub.registerTrack(room.m_identity, m_name, false))
        {
        }

        ~DataPublisher() override
        {
            m_room.m_hub.unregisterTrack(m_sid);
        }

        bool push(std::vector<std::uint8_t>&& payload, std::uint64_t userTimestampUs) override
        {
            m_room.deliverData(m_name, payload, userTimestampUs);
            return true;
        }

    private:
        MockRoom& m_room;
        std::string m_name;
        std::string m_sid;
    };

    void notifyParticipant(const std::string& identity, bool connected)
    {
        std::function<void(const std::string&)> callback;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            callback = connected ? m_events.participantConnected : m_events.participantDisconnected;
        }
        if (callback)
        {
            callback(identity);
        }
    }

    void deliverVideo(const std::string& trackName,
                      const std::uint8_t* rgba,
                      int width,
                      int height,
                      const FrameMetadata& metadata)
    {
        for (MockRoom* subscriber : m_hub.rooms())
        {
            if (subscriber == this)
            {
                continue;
            }
            dinrail::livekit_transport::VideoFrameHandler handler;
            {
                std::lock_guard<std::mutex> lock(subscriber->m_mutex);
                const auto it = subscriber->m_videoHandlers.find({m_identity, trackName});
                if (it == subscriber->m_videoHandlers.end())
                {
                    continue;
                }
                handler = it->second;
            }
            handler(rgba, width, height, metadata);
        }
    }

    void deliverI420(const std::string& trackName,
                     const std::uint8_t* y,
                     const std::uint8_t* u,
                     const std::uint8_t* v,
                     int width,
                     int height,
                     const FrameMetadata& metadata)
    {
        for (MockRoom* subscriber : m_hub.rooms())
        {
            if (subscriber == this)
            {
                continue;
            }
            dinrail::livekit_transport::I420FrameHandler handler;
            dinrail::livekit_transport::VideoFrameHandler rgbaHandler;
            {
                std::lock_guard<std::mutex> lock(subscriber->m_mutex);
                const auto it = subscriber->m_i420Handlers.find({m_identity, trackName});
                if (it == subscriber->m_i420Handlers.end())
                {
                    // Like the SDK, that converts the frames for the subscribers of RGBA
                    const auto rgba = subscriber->m_videoHandlers.find({m_identity, trackName});
                    if (rgba == subscriber->m_videoHandlers.end())
                    {
                        continue;
                    }
                    rgbaHandler = rgba->second;
                } else
                {
                    handler = it->second;
                }
            }
            if (rgbaHandler)
            {
                const int uvSize = ((width + 1) / 2) * ((height + 1) / 2);
                cv::Mat yuv(height + (height + 1) / 2, width, CV_8UC1);
                std::copy(y, y + width * height, yuv.data);
                std::copy(u, u + uvSize, yuv.data + width * height);
                std::copy(v, v + uvSize, yuv.data + width * height + uvSize);
                cv::Mat rgba;
                cv::cvtColor(yuv, rgba, cv::COLOR_YUV2RGBA_I420);
                rgbaHandler(rgba.data, width, height, metadata);
                continue;
            }
            dinrail::livekit_transport::I420Frame frame;
            frame.y = y;
            frame.u = u;
            frame.v = v;
            frame.yStride = width;
            frame.uvStride = (width + 1) / 2;
            frame.width = width;
            frame.height = height;
            handler(frame, metadata);
        }
    }

    void deliverData(const std::string& trackName,
                     const std::vector<std::uint8_t>& payload,
                     std::uint64_t userTimestampUs)
    {
        for (MockRoom* subscriber : m_hub.rooms())
        {
            if (subscriber == this)
            {
                continue;
            }
            dinrail::livekit_transport::DataFrameHandler handler;
            {
                std::lock_guard<std::mutex> lock(subscriber->m_mutex);
                const auto it = subscriber->m_dataHandlers.find({m_identity, trackName});
                if (it == subscriber->m_dataHandlers.end())
                {
                    continue;
                }
                handler = it->second;
            }
            handler(payload, userTimestampUs);
        }
    }

    MockHub& m_hub;
    std::string m_identity;
    bool m_connected{false};

    std::mutex m_mutex;
    dinrail::livekit_transport::RoomEvents m_events;
    std::map<std::string, dinrail::livekit_transport::RpcHandler> m_rpcHandlers;
    std::map<std::pair<std::string, std::string>, dinrail::livekit_transport::VideoFrameHandler>
        m_videoHandlers;
    std::map<std::pair<std::string, std::string>, dinrail::livekit_transport::I420FrameHandler>
        m_i420Handlers;
    std::map<std::pair<std::string, std::string>, dinrail::livekit_transport::DataFrameHandler>
        m_dataHandlers;
};

} // namespace mock

#endif // DINRAIL_MOCK_LIVEKIT_H
