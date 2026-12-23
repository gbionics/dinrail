// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_MULTIPLEIMAGES_NWC_LIVEKIT_H
#define DINRAIL_MULTIPLEIMAGES_NWC_LIVEKIT_H

#include "DepthPacking.h"
#include "LiveKitTransport.h"
#include "MultipleImagesLiveKitProtocol.h"

#include <dinrail/IMultipleImages.h>

#include <yarp/dev/DeviceDriver.h>

#include <opencv2/core/mat.hpp>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

// clang-format off
/**
 * @brief `dr_multipleimages_nwc_livekit`: network wrapper client that exposes
 * dinrail::IMultipleImages for the images streamed by a `dr_multipleimages_nws_livekit` through
 * LiveKit (WebRTC).
 *
 * The device joins the LiveKit room of the server, and asks it to stream only the listed images,
 * at the listed size and at the given rate, so that each client can tune the bandwidth that it uses.
 *
 * | Parameter name  | Type   | Units | Default Value   | Required | Description                                                                                       |
 * |:---------------:|:------:|:-----:|:---------------:|:--------:|:-------------------------------------------------------------------------------------------------:|
 * | url             | string | -     | `LIVEKIT_URL`   | No       | URL of the LiveKit server, default `ws://127.0.0.1:7880`                                          |
 * | token           | string | -     | `LIVEKIT_TOKEN` | No (*)   | Access token of this participant. The identity in the token must be unique in the room            |
 * | api_key         | string | -     | `LIVEKIT_API_KEY`| No (*)  | API key used to create the token if `token` is not set                                            |
 * | api_secret      | string | -     | `LIVEKIT_API_SECRET`| No (*) | API secret used to create the token if `token` is not set                                       |
 * | identity        | string | -     | `client-<random>`| No      | Identity of the client in the token that is created. It must be unique in the room                |
 * | room_name       | string | -     | `dinrail`       | No       | Room of the token that is created. Otherwise, if set, the device fails to open if the room of the token is different |
 * | server_identity | string | -     | -               | Yes      | Identity of the participant running `dr_multipleimages_nws_livekit`                               |
 * | fps             | double | Hz    | `fps` of the server | No   | Rate of all the images, at most the `fps` of the server. They are sent together, from the same acquisition |
 * | sync_tolerance  | double | s     | 0.01            | No       | Maximum difference between the stamps of two images to consider them synchronized                 |
 * | packing_threads | int    | -     | 0 (OpenCV)      | No       | Maximum number of threads used to unpack the `lossy` depth images: 0 lets OpenCV choose (usually all the cores), 1 uses the calling thread |
 * | images          | group  | -     | -               | Yes      | One subgroup for each requested image, named as the image, see below                              |
 *
 * (*) If the parameter is missing, the environment variable in the default value column is used. The
 * token is created if it is missing, see the README.
 *
 * Each subgroup of `images` is named as the image, and it has these parameters for every image:
 *
 * | Parameter name | Type   | Units | Default Value | Required | Description                                                                              |
 * |:--------------:|:------:|:-----:|:-------------:|:--------:|:----------------------------------------------------------------------------------------:|
 * | width          | int    | pixel | 0 (native)    | No       | Width of the image. If width and height are set, the image is cropped to their aspect ratio |
 * | height         | int    | pixel | 0 (native)    | No       | Height of the image, it must be set together with width                                  |
 * | codec          | string | -     | server: `video_codec` | No | Codec of the video track (`vp8`, `vp9`, `h264`, `h265` or `av1`). Not for a depth image that is sent without loss, as it is not a video |
 * | group          | string | -     | -             | No       | Name of a group of images that are sent together as a single image, see below            |
 *
 * The images with the same `group` are sent by the server as a single image (in a single video
 * track, or in a single message for the lossless depth images), and the device separates them, so
 * that the user does not see the difference. As they come from the same frame, they cannot lose
 * their synchronization, and they all have the stamp of the device. The images of a
 * group must have the same format, `encoding`, `range_m`, `step_mm` and `codec`, and after the
 * resizing they must have the same width (they are stacked vertically) or the same height (they are
 * placed side by side), otherwise the device fails to open. The size of a lossy depth image must be
 * even, as for the other ones.
 *
 * The images that are not depth images are always sent as a video, with a lossy codec. A depth
 * image has these additional parameters, that **only a depth image can have**: the device fails to
 * open if another image has any of them.
 *
 * | Parameter name | Type   | Units | Default Value | Required | Description                                                                              |
 * |:--------------:|:------:|:-----:|:-------------:|:--------:|:----------------------------------------------------------------------------------------:|
 * | encoding       | string | -     | `lossless`    | No       | `lossless` sends the depth as it is, `lossy` packs it in a video: much smaller but approximated, see below |
 * | range_m        | double | m     | server: 5     | No       | Only with `encoding` `lossy`: distance up to which the error is smallest, it grows beyond it |
 * | step_mm        | double | mm    | server: 2     | No       | Only with `encoding` `lossy`: quantization step of the depth close to the sensor         |
 *
 * `range_m` and `step_mm` without `lossy` are an error too, for any image.
 *
 * For example, in a yarprobotinterface xml file:
 * ~~~xml
 * <param name="fps">15</param>
 * <group name="images">
 *   <group name="rgb"><param name="width">640</param><param name="height">480</param></group>
 *   <group name="depth"><param name="width">320</param><param name="height">240</param></group>
 * </group>
 * ~~~
 *
 * The device fails to open if the server rejects the request. If the connection is lost, or
 * the server restarts, the request is sent again as soon as possible.
 *
 * A lossless depth image is received as a reliable message, so it is complete. If the link is not
 * fast enough (about 8 MB/s of compressed depth in the tests on localhost), the server skips images
 * and the rate is lower than the requested one. An image that is incomplete anyway is discarded (with a
 * warning) and the previous one stays the most recent.
 *
 * With the encoding `lossy` the depth image is packed in a video track, see DepthPacking: the frames
 * arrive at the constant rate that was requested, but the depth has an error that depends on the
 * distance (a few millimetres up to `range_m`) and that the video codec can increase. The pixels
 * without measurement are preserved. The image size must be even.
 *
 * Each image reported by getImages() has the stamp that the server read from the device, that
 * travels in the same frame as the image (with a resolution of 1 microsecond). The images are taken
 * from the most recent set of frames whose stamps differ by at most `sync_tolerance`, as the
 * images sent together arrive on different tracks. If there is none, the most recent frame of
 * each image is returned: the stamp of the set is the most recent one, and the other images are
 * valid if their stamp differs by at most `sync_tolerance`, otherwise they are reported as
 * dinrail::ImageState::NOT_SYNCHRONIZED. Images that have not been received yet are
 * dinrail::ImageState::MISSING. The images are as large as requested, and the intrinsics are
 * the ones of the image after cropping and resizing.
 */
// clang-format on
class DinRailMultipleImagesNWCLiveKit : public yarp::dev::DeviceDriver,
                                        public dinrail::IMultipleImages
{
public:
    DinRailMultipleImagesNWCLiveKit() = default;
    DinRailMultipleImagesNWCLiveKit(const DinRailMultipleImagesNWCLiveKit&) = delete;
    DinRailMultipleImagesNWCLiveKit(DinRailMultipleImagesNWCLiveKit&&) = delete;
    DinRailMultipleImagesNWCLiveKit& operator=(const DinRailMultipleImagesNWCLiveKit&) = delete;
    DinRailMultipleImagesNWCLiveKit& operator=(DinRailMultipleImagesNWCLiveKit&&) = delete;
    ~DinRailMultipleImagesNWCLiveKit() override;

    // yarp::dev::DeviceDriver
    bool open(yarp::os::Searchable& config) override;
    bool close() override;

    // dinrail::IMultipleImages
    dinrail::Status getImageNames(std::vector<std::string>& imageNames) override;
    dinrail::Status getImages(dinrail::MultipleImagesData& data) override;
    dinrail::Status getImageIntrinsics(const std::string& imageName,
                                       dinrail::CameraIntrinsics& intrinsics) override;
    dinrail::Status
    getImagesFrameNames(std::unordered_map<std::string, std::string>& frameNames) override;
    dinrail::Status getImagesExtrinsics(const std::string& referenceFrameName,
                                        dinrail::ImagesExtrinsics& extrinsics) override;

    /**
     * @brief Replace the factory of the LiveKit room. It must be called before open().
     *
     * Used to test the device without a LiveKit server.
     */
    void setRoomFactory(dinrail::livekit_transport::RoomFactory factory);

private:
    struct ReceivedFrame
    {
        dinrail::Stamp stamp;
        cv::Mat image;
    };

    // A depth image that is received in chunks, and that is not complete yet
    struct DepthAssembly
    {
        dinrail::Stamp stamp;
        cv::Mat image;
        std::set<std::uint32_t> receivedChunks;
        std::uint64_t receivedPixels{0};
    };

    struct ImageState
    {
        dinrail::multipleimages_livekit::ImageStream stream;
        bool streamKnown{false};
        // The name of the stream that carries the image: the one of the image, or the one of its
        // group, that is shared by the images that are sent together
        std::string streamName;
        // The unpacking of a `lossy` depth image
        std::optional<dinrail::multipleimages_livekit::DepthPacking> packing;

        // The most recent frames, from the oldest one. Each of them has its own stamp.
        std::deque<ReceivedFrame> history;

        // The depth image being received, and the time of the last one that was finished, to
        // discard the late chunks of the images that are already finished. They are kept by the
        // first image of the stream, as the one that is received has the images of the whole group.
        std::optional<DepthAssembly> assembly;
        std::optional<std::chrono::nanoseconds> lastFinished;
        // Depth images that were discarded for the lack of pixels, to tell it to the user
        int discardedDepth{0};
        std::chrono::steady_clock::time_point lastDiscardWarning;
    };

    bool parseImages(yarp::os::Searchable& config);
    dinrail::Status configureStreams();
    dinrail::Status
    callRpc(const std::string& method, const std::string& payload, std::string& response);
    void requestConfiguration();
    void workerLoop();

    // The images carried by a stream, sorted by name: just one, unless they are a group. Empty if
    // the streams are not known yet. The mutex must be locked.
    std::vector<ImageState*> streamImages(const std::string& streamName);
    // Split an image of a stream between the images that it carries, and store them with its stamp
    void storeStream(const std::string& streamName, const dinrail::Stamp& stamp, cv::Mat&& frame);

    void onVideoFrame(const std::string& streamName,
                      const std::uint8_t* rgba,
                      int width,
                      int height,
                      const std::optional<dinrail::livekit_transport::FrameMetadata>& metadata);
    void onPackedFrame(const std::string& streamName,
                       const dinrail::livekit_transport::I420Frame& frame,
                       const std::optional<dinrail::livekit_transport::FrameMetadata>& metadata);
    void onDepthChunk(const std::string& streamName, const std::vector<std::uint8_t>& payload);
    void addDepthChunk(ImageState& state,
                       const dinrail::multipleimages_livekit::DepthChunk& chunk,
                       const std::vector<std::uint16_t>& pixels);
    void finishDepth(ImageState& state, DepthAssembly&& assembly);
    void discardDepth(ImageState& state, const DepthAssembly& assembly);
    static void storeFrame(ImageState& state, const dinrail::Stamp& stamp, cv::Mat&& frame);

    dinrail::livekit_transport::RoomFactory m_roomFactory{
        &dinrail::livekit_transport::createSdkRoom};
    std::string m_serverIdentity;
    int m_packingThreads{0};
    std::chrono::nanoseconds m_syncTolerance{std::chrono::milliseconds(10)};
    std::vector<dinrail::multipleimages_livekit::ImageRequest> m_requests;
    double m_fps{0.0};
    // How much older than the newest frame a synchronized set of images can be, to wait for the
    // images that travel on another track. It is a bit more than the period of the images.
    std::chrono::nanoseconds m_maxLag{0};

    std::mutex m_mutex;
    std::shared_ptr<dinrail::livekit_transport::IRoom> m_room;
    std::map<std::string, ImageState> m_images;
    bool m_configured{false};

    std::mutex m_workerMutex;
    std::condition_variable m_workerCondition;
    std::thread m_worker;
    bool m_configurationRequested{false};
    bool m_stopWorker{false};
};

#endif // DINRAIL_MULTIPLEIMAGES_NWC_LIVEKIT_H
