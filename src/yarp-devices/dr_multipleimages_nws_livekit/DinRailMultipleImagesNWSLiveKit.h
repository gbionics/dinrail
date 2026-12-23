// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_MULTIPLEIMAGES_NWS_LIVEKIT_H
#define DINRAIL_MULTIPLEIMAGES_NWS_LIVEKIT_H

#include "DepthPacking.h"
#include "ImageStreamTransform.h"
#include "LiveKitTransport.h"
#include "MultipleImagesLiveKitProtocol.h"
#include "PrecisePeriodicThread.h"

#include <dinrail/IMultipleImages.h>

#include <yarp/dev/DeviceDriver.h>
#include <yarp/dev/WrapperSingle.h>

#include <opencv2/core/mat.hpp>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

// clang-format off
/**
 * @brief `dr_multipleimages_nws_livekit`: network wrapper server for dinrail::IMultipleImages
 * that streams the images through LiveKit (WebRTC).
 *
 * The device joins a LiveKit room, and streams the images of the attached device to the
 * `dr_multipleimages_nwc_livekit` clients in the same room. Each client chooses the images, the
 * resolution and the rate that it needs, so that the bandwidth can be tuned for each of them:
 * the server crops (to keep the aspect ratio), downscales and decimates the images separately
 * for each client, and it publishes dedicated tracks for it.
 * Nothing is captured, converted or encoded while there are no clients.
 *
 * | Parameter name       | Type   | Units  | Default Value  | Required | Description                                                                                                  |
 * |:--------------------:|:------:|:------:|:--------------:|:--------:|:------------------------------------------------------------------------------------------------------------:|
 * | url                  | string | -      | `LIVEKIT_URL`  | No       | URL of the LiveKit server, default `ws://127.0.0.1:7880`                                                     |
 * | token                | string | -      | `LIVEKIT_TOKEN`| No (*)   | Access token of this participant, that determines the room and the identity of the server                    |
 * | api_key              | string | -      | `LIVEKIT_API_KEY`| No (*) | API key used to create the token if `token` is not set                                                       |
 * | api_secret           | string | -      | `LIVEKIT_API_SECRET`| No (*) | API secret used to create the token if `token` is not set                                                 |
 * | identity             | string | -      | `robot`        | No       | Identity of the server in the token that is created                                                          |
 * | room_name            | string | -      | `dinrail`      | No       | Room of the token that is created. Otherwise, if set, the device fails to open if the room of the token is different |
 * | fps                  | double | Hz     | 30             | No       | Maximum rate of the images: the rate at which the images are read, and the highest that a client can request |
 * | max_clients          | int    | -      | 4              | No       | Maximum number of clients streaming at the same time                                                         |
 * | video_codec          | string | -      | (SDK default)   | No      | Codec of the video tracks (RGB, colormap and `lossy` depth images): `vp8`, `vp9`, `h264`, `h265` or `av1`. A client can choose another one for each image |
 * | packing_threads      | int    | -      | 0 (OpenCV)     | No       | Maximum number of threads used to pack the depth images of the clients that request `lossy`: 0 lets OpenCV choose (usually all the cores), 1 uses the calling thread |
 * | depth_video_bitrate  | int    | kbit/s | 0 (automatic)  | No       | Bitrate of each depth image that a client requests as `lossy` (packed in a video). 0 is 0.35 bit per pixel at the rate of the client |
 * | max_total_pixel_rate | double | pixel/s| 0 (no limit)   | No       | Maximum sum, over all the clients and images, of `width * height * fps`                                      |
 *
 * (*) If the parameter is missing, the environment variable in the default value column is used. The
 * token is created if it is missing, see the README.
 *
 * The token must allow to publish video and data, and the tracks are published asynchronously after
 * a request is accepted. See the README for the details and the wire protocol.
 *
 * A request that cannot be satisfied (unknown image, image not available yet, resolution larger
 * than the native one, rate higher than `fps`, or a limit exceeded) is rejected as a whole.
 *
 * The images are streamed as follows:
 * - BGR8 and BGRA8 images use a video track named `<client identity>/<image name>`;
 * - DEPTH16 images that are sent without loss use messages named `<client identity>/<image
 *   name>/depth`, with the losslessly compressed 16-bit values, see
 *   `MultipleImagesLiveKitProtocol.h`. They are sent as reliable byte streams, only to the client
 *   that asked for them, so the images that arrive are complete. The link has a limited
 *   throughput (about 8 MB/s in the tests on localhost): if the previous image has not been sent
 *   yet when a new one is due, the new one is skipped;
 * - every frame carries the stamp of its image;
 * - the images that a client requests in a `group` are sent as a single image of the same kind,
 *   stacked vertically if they have the same width, otherwise side by side if they have the same
 *   height, with the stamp of the device. The track is named `<client identity>/group/<group>`
 *   (and `<client identity>/group/<group>/depth` for the lossless depth images). A group is sent
 *   only when all its images are valid, that is available and synchronized in the device.
 *
 * Video tracks are encoded by LiveKit with a lossy codec and without alpha channel.
 *
 * The tracks are named after the client, and every client subscribes only to its own, so that
 * the bandwidth of a client is not affected by the requests of the others. The LiveKit SDK does
 * not allow to restrict the subscription to a video track to a participant, so what is published
 * is visible to the participants that are allowed to subscribe by their token: use a separate room
 * for clients that must not see the images of each other. The lossless depth images are sent only
 * to the client that requested them.
 */
// clang-format on
class DinRailMultipleImagesNWSLiveKit : public yarp::dev::DeviceDriver,
                                        public yarp::dev::WrapperSingle
{
public:
    DinRailMultipleImagesNWSLiveKit();
    DinRailMultipleImagesNWSLiveKit(const DinRailMultipleImagesNWSLiveKit&) = delete;
    DinRailMultipleImagesNWSLiveKit(DinRailMultipleImagesNWSLiveKit&&) = delete;
    DinRailMultipleImagesNWSLiveKit& operator=(const DinRailMultipleImagesNWSLiveKit&) = delete;
    DinRailMultipleImagesNWSLiveKit& operator=(DinRailMultipleImagesNWSLiveKit&&) = delete;
    ~DinRailMultipleImagesNWSLiveKit() override;

    // yarp::dev::DeviceDriver
    bool open(yarp::os::Searchable& config) override;
    bool close() override;

    // yarp::dev::WrapperSingle
    bool attach(yarp::dev::PolyDriver* poly) override;
    bool detach() override;

    /**
     * @brief Read the images of the device and send them to the clients that are due. It is called
     * periodically by the thread of the device, that is started by attach().
     */
    void run();
    bool start();
    void stop();
    bool isRunning() const;

    /**
     * @brief Replace the factory of the LiveKit room. It must be called before open().
     *
     * Used to test the device without a LiveKit server.
     */
    void setRoomFactory(dinrail::livekit_transport::RoomFactory factory);

    /**
     * @brief Replace the clock that decides when a frame is due. Used for testing.
     */
    void setClock(std::function<std::chrono::steady_clock::time_point()> clock);

    /**
     * @brief Send the chunks of the depth images immediately, instead of spreading them over the
     * period of the images. Used for testing, where the time is not real.
     */
    void setPacedDepth(bool paced);

    /**
     * @brief Wait until the tracks of the clients have been published or removed.
     *
     * The tracks are published asynchronously after a request, as the LiveKit SDK does not allow to
     * do it in the handlers of its RPCs and events. Used for testing.
     */
    void waitForPendingJobs();

    /**
     * @brief Description of an image of the attached device.
     */
    struct ImageDescription
    {
        std::string name;
        dinrail::ImageFormat format{dinrail::ImageFormat::BGR8};
        int width{0};
        int height{0};
        dinrail::ImageState state{dinrail::ImageState::MISSING};
        dinrail::Stamp stamp;
        // How many times per second the stamp of the image really changes, measured while the
        // device samples the source (that is, while it has clients). Not set if it is not being
        // sampled or if there is not enough data yet. It cannot exceed the rate of the device.
        std::optional<double> updateRate;
    };

    /**
     * @brief Snapshot of the attached device, for example to show it in a user interface.
     */
    struct SourceDescription
    {
        bool attached{false};
        // Highest rate that a client can request
        double maxFps{0.0};
        dinrail::Stamp stamp;
        std::vector<ImageDescription> images;
    };

    /**
     * @brief Read the images of the attached device and describe them.
     * @return The description, with `attached` false if no device is attached or it cannot provide
     * the images.
     */
    SourceDescription describeSource();

private:
    // Observed changes of the stamp of an image
    struct UpdateTracker
    {
        std::optional<dinrail::Stamp> last;
        std::deque<std::chrono::steady_clock::time_point> changes;
    };

    void sampleUpdates(std::chrono::steady_clock::time_point now);
    std::chrono::steady_clock::duration updateSamplingTimeout() const;

    // The depth data track of a client image, and the chunks that are waiting to be sent
    struct DepthChannel;
    // Thread that sends the chunks of the depth images at the time that is due
    class DepthSender;

    // An image of the device, and where it is in the image of its stream
    struct StreamMember
    {
        std::string name;
        dinrail::multipleimages_livekit::ImageStreamTransform transform;
        cv::Point offset;
    };

    // An image sent to a client: the one of a track, that can be made of several images of the
    // device that were requested as a group
    struct ClientStream
    {
        // The name of the image, or the one that is used for the track of a group
        std::string name;
        std::string group;
        std::vector<StreamMember> members;
        // Size of the image of the track
        cv::Size size;
        dinrail::ImageFormat format{dinrail::ImageFormat::BGR8};
        // A DEPTH16 image rendered with colors is sent as a video, with the depth range
        bool colormap{false};
        double rangeMin{0.0};
        double rangeMax{0.0};
        // A DEPTH16 image packed in a video, as a lossy approximation
        bool packed{false};
        std::optional<dinrail::multipleimages_livekit::DepthPacking> packing;
        double packRangeMm{0.0};
        double packStepMm{0.0};
        dinrail::livekit_transport::VideoCodec codec{
            dinrail::livekit_transport::VideoCodec::Default};
        cv::Mat yuv;
        cv::Mat packY;
        cv::Mat packU;
        cv::Mat packV;
        std::unique_ptr<dinrail::livekit_transport::IVideoTrackPublisher> video;
        std::shared_ptr<DepthChannel> depth;
        cv::Mat resized;
        cv::Mat gray;
        cv::Mat color;
        cv::Mat rgba;

        // The image is sent with a data track instead of a video track
        bool sentAsData() const
        {
            return dinrail::multipleimages_livekit::usesDataTrack(format) && !colormap && !packed;
        }
    };

    struct Client
    {
        std::vector<ClientStream> streams;
        // All the images are sent together at this rate
        double fps{0.0};
        std::chrono::nanoseconds interval{0};
        std::optional<std::chrono::steady_clock::time_point> nextSend;
        double pixelRate{0.0};
        // Identifies the request, to discard the tracks of one that was replaced or removed
        std::uint64_t generation{0};
        // The images are streamed only when the tracks are published
        bool ready{false};
    };

    std::string handleConfigure(const std::string& caller, const std::string& payload);
    std::string handleGetIntrinsics(const std::string& caller, const std::string& payload);
    std::string handleGetFrameNames(const std::string& caller);
    std::string handleGetExtrinsics(const std::string& caller, const std::string& payload);

    void publishToClient(Client& client, std::chrono::steady_clock::time_point now);

    // Place the images of a group one after the other, and compute the size of the stream:
    // vertically if they all have the same width, otherwise side by side if they have the same
    // height. It fails if they have no common dimension.
    static bool layoutMembers(ClientStream& stream);

    // The following functions talk to the LiveKit SDK, that can block until the room answers.
    // They run in the worker thread, with no lock held, and never in the SDK handlers.
    void publishClient(const std::string& identity,
                       std::uint64_t generation,
                       std::shared_ptr<Client> replaced);
    void removeClient(const std::string& identity);
    void removeAllClients();

    void enqueueJob(std::function<void()> job);
    void workerLoop();
    void stopWorker();

    std::mutex m_mutex;
    dinrail::IMultipleImages* m_sensor{nullptr};
    dinrail::MultipleImagesData m_data;
    std::map<std::string, UpdateTracker> m_updateTrackers;
    std::optional<std::chrono::steady_clock::time_point> m_updateStart;
    std::optional<std::chrono::steady_clock::time_point> m_lastUpdateSample;

    dinrail::livekit_transport::RoomFactory m_roomFactory;
    std::function<std::chrono::steady_clock::time_point()> m_clock;
    std::unique_ptr<dinrail::livekit_transport::IRoom> m_room;
    std::map<std::string, Client> m_clients;
    std::uint64_t m_lastGeneration{0};

    std::mutex m_jobsMutex;
    std::condition_variable m_jobsCondition;
    std::deque<std::function<void()>> m_jobs;
    std::thread m_worker;
    bool m_jobRunning{false};
    bool m_stopWorker{false};

    double m_period{0.033};

    std::size_t m_maxClients{4};
    int m_depthVideoBitrateKbps{0};
    int m_packingThreads{0};
    dinrail::livekit_transport::VideoCodec m_videoCodec{
        dinrail::livekit_transport::VideoCodec::Default};
    bool m_pacedDepth{true};
    std::unique_ptr<DepthSender> m_depthSender;
    double m_maxTotalPixelRate{0.0};

    // Last, so that its thread is stopped first
    dinrail::livekit_transport::PrecisePeriodicThread m_cycle;
};

#endif // DINRAIL_MULTIPLEIMAGES_NWS_LIVEKIT_H
