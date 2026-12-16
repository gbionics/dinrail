// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "DinRailMultipleImagesNWCLiveKit.h"
#include "DinRailMultipleImagesNWSLiveKit.h"
#include "ImageStreamTransform.h"
#include "MockLiveKit.h"
#include "MultipleImagesLiveKitProtocol.h"
#include "SimulatedCamera.h"

#include <yarp/dev/Drivers.h>
#include <yarp/dev/PolyDriver.h>
#include <yarp/dev/WrapperSingle.h>
#include <yarp/os/Network.h>
#include <yarp/os/Property.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <opencv2/core.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

using namespace std::chrono_literals;
using dinrail::multipleimages_livekit::ImageStreamTransform;

namespace
{

constexpr int kWidth = 64;
constexpr int kHeight = 48;

using mock::SimulatedCamera;

// A server with a camera, and the possibility to open clients in the same mock LiveKit room.
class Setup
{
public:
    explicit Setup(const std::string& serverParameters = "")
        : m_serverParameters(serverParameters)
    {
        m_server.setClock([this] { return m_now; });
        m_server.setRoomFactory([this] { return std::make_unique<mock::MockRoom>(hub, "robot"); });
        REQUIRE(openServer());
    }

    bool openServer()
    {
        yarp::os::Property config;
        config.fromString(m_serverParameters);
        config.put("url", "ws://mock");
        config.put("token", "mock_token");
        config.put("room_name", "test_room");
        config.put("fps", 30.0);
        if (!m_server.open(config) || !m_server.attach(&m_camera.driver()))
        {
            return false;
        }
        // The cycles are triggered by the tests, not by the thread.
        m_server.stop();
        return true;
    }

    // Open a client, with the given images in the yarp bottle syntax.
    std::unique_ptr<DinRailMultipleImagesNWCLiveKit>
    openClient(const std::string& identity, const std::string& images)
    {
        auto client = std::make_unique<DinRailMultipleImagesNWCLiveKit>();
        client->setRoomFactory(
            [this, identity] { return std::make_unique<mock::MockRoom>(hub, identity); });
        yarp::os::Property config;
        config.fromString(images);
        config.put("url", "ws://mock");
        config.put("token", "mock_token");
        config.put("room_name", "test_room");
        config.put("server_identity", "robot");
        if (!client->open(config))
        {
            return nullptr;
        }
        settle();
        return client;
    }

    // Wait for the server to finish publishing or removing the tracks of the clients.
    void settle()
    {
        m_server.waitForPendingJobs();
    }

    // Acquire new images after some time, and give the server the possibility to send them.
    void step(std::chrono::milliseconds elapsed,
              dinrail::ImageState depthState = dinrail::ImageState::VALID)
    {
        m_now += elapsed;
        m_cameraTime += elapsed;
        m_camera.acquire(m_cameraTime, ++m_sequence, depthState);
        m_server.run();
    }

    int sequence() const
    {
        return m_sequence;
    }

    std::chrono::nanoseconds cameraTime() const
    {
        return m_cameraTime;
    }

    SimulatedCamera& camera()
    {
        return m_camera;
    }

    DinRailMultipleImagesNWSLiveKit& server()
    {
        return m_server;
    }

    mock::MockHub hub;

private:
    std::string m_serverParameters;
    yarp::os::Network m_network;
    SimulatedCamera m_camera{kWidth, kHeight};
    DinRailMultipleImagesNWSLiveKit m_server;
    std::chrono::steady_clock::time_point m_now{std::chrono::steady_clock::time_point{} + 1s};
    std::chrono::nanoseconds m_cameraTime{1000ns};
    int m_sequence{0};
};

template <class Predicate> bool waitFor(Predicate&& predicate)
{
    for (int i = 0; i < 500; ++i)
    {
        if (predicate())
        {
            return true;
        }
        std::this_thread::sleep_for(20ms);
    }
    return false;
}

bool sameImage(const cv::Mat& a, const cv::Mat& b)
{
    return a.size() == b.size() && a.type() == b.type()
           && cv::countNonZero(a.reshape(1) != b.reshape(1)) == 0;
}

constexpr const char* kTwoImages = "(fps 10) (images (rgb (width 32) (height 24)) (depth))";

} // namespace

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::LocalServer", "[.livekit_server]")
{
    // Manual test with the real LiveKit SDK. Start `livekit-server --dev` and set:
    // LIVEKIT_URL, LIVEKIT_SERVER_TOKEN (identity LIVEKIT_SERVER_IDENTITY) and
    // LIVEKIT_CLIENT_TOKEN (another identity), all for the same room.
    const auto env = [](const char* name) {
        const char* value = std::getenv(name);
        return value != nullptr ? std::string(value) : std::string();
    };
    const std::string url = env("LIVEKIT_URL");
    const std::string serverToken = env("LIVEKIT_SERVER_TOKEN");
    const std::string clientToken = env("LIVEKIT_CLIENT_TOKEN");
    const std::string serverIdentity = env("LIVEKIT_SERVER_IDENTITY");
    REQUIRE_FALSE(url.empty());
    REQUIRE_FALSE(serverToken.empty());
    REQUIRE_FALSE(clientToken.empty());
    REQUIRE_FALSE(serverIdentity.empty());

    yarp::os::Network network;
    SimulatedCamera camera(640, 480);

    std::atomic<bool> running{true};
    std::thread producer([&] {
        const auto start = std::chrono::steady_clock::now();
        for (int sequence = 1; running; ++sequence)
        {
            camera.acquire(std::chrono::steady_clock::now() - start, sequence);
            std::this_thread::sleep_for(20ms);
        }
    });
    // Also stops the thread when a REQUIRE fails.
    struct Joiner
    {
        std::atomic<bool>& running;
        std::thread& thread;
        ~Joiner()
        {
            running = false;
            thread.join();
        }
    } joiner{running, producer};

    DinRailMultipleImagesNWSLiveKit server;
    yarp::os::Property serverConfig;
    serverConfig.put("url", url);
    serverConfig.put("token", serverToken);
    serverConfig.put("fps", 20.0);
    REQUIRE(server.open(serverConfig));
    REQUIRE(server.attach(&camera.driver()));

    DinRailMultipleImagesNWCLiveKit client;
    yarp::os::Property clientConfig;
    clientConfig.fromString("(fps 10) (images (rgb (width 320) (height 240)) (depth))");
    clientConfig.put("url", url);
    clientConfig.put("token", clientToken);
    clientConfig.put("server_identity", serverIdentity);
    REQUIRE(client.open(clientConfig));

    dinrail::MultipleImagesData data;
    const auto allReceived = [&] {
        return client.getImages(data).ok()
               && std::none_of(data.images.begin(), data.images.end(), [](const auto& entry) {
                      return entry.second.status.state() == dinrail::ImageState::MISSING;
                  });
    };
    REQUIRE(waitFor(allReceived));

    // The video codec is lossy, so the colors are only approximately the same.
    const dinrail::ImageSample& rgb = data.images.at("rgb");
    REQUIRE(dinrail::hasImageFormat(rgb.image, dinrail::ImageFormat::BGR8));
    CHECK(rgb.image.size() == cv::Size(320, 240));
    const cv::Vec3b pixel = rgb.image.at<cv::Vec3b>(120, 160);
    CHECK(std::abs(pixel[1] - 20) < 15);
    CHECK(std::abs(pixel[2] - 30) < 15);

    // Depth is lossless.
    const dinrail::ImageSample& depth = data.images.at("depth");
    CHECK(sameImage(depth.image, camera.depthImage()));

    // The stamps advance with the new images.
    std::set<int> sequences;
    REQUIRE(waitFor([&] {
        if (client.getImages(data).ok())
        {
            sequences.insert(data.stamp.sequenceNumber);
        }
        return sequences.size() >= 5;
    }));

    dinrail::CameraIntrinsics intrinsics;
    REQUIRE(client.getImageIntrinsics("rgb", intrinsics).ok());
    CHECK(intrinsics.cameraMatrix(0, 0) == Catch::Approx(25.0));

    client.close();
    server.close();
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::ImageStreamTransform", "[yarp::dev]")
{
    SECTION("Native size")
    {
        const auto transform = ImageStreamTransform::compute({64, 48}, 0, 0);
        REQUIRE(transform);
        CHECK(transform->size() == cv::Size(64, 48));
        CHECK(transform->crop() == cv::Rect(0, 0, 64, 48));
    }

    SECTION("Same aspect ratio is only scaled")
    {
        const auto transform = ImageStreamTransform::compute({64, 48}, 32, 24);
        REQUIRE(transform);
        CHECK(transform->crop() == cv::Rect(0, 0, 64, 48));
        CHECK(transform->size() == cv::Size(32, 24));
    }

    SECTION("Wider image is cropped symmetrically")
    {
        const auto transform = ImageStreamTransform::compute({64, 48}, 16, 16);
        REQUIRE(transform);
        CHECK(transform->crop() == cv::Rect(8, 0, 48, 48));
    }

    SECTION("Taller image is cropped symmetrically")
    {
        const auto transform = ImageStreamTransform::compute({64, 48}, 64, 24);
        REQUIRE(transform);
        CHECK(transform->crop() == cv::Rect(0, 12, 64, 24));
    }

    SECTION("Invalid requests")
    {
        CHECK_FALSE(ImageStreamTransform::compute({64, 48}, 128, 96));
        CHECK_FALSE(ImageStreamTransform::compute({64, 48}, 65, 10));
        CHECK_FALSE(ImageStreamTransform::compute({64, 48}, 32, 0));
        CHECK_FALSE(ImageStreamTransform::compute({64, 48}, -32, -24));
    }

    SECTION("Intrinsics follow the crop and the scaling")
    {
        const auto transform = ImageStreamTransform::compute({64, 48}, 16, 16);
        REQUIRE(transform);
        dinrail::CameraIntrinsics native;
        native.cameraMatrix = cv::Matx33d(50, 0, 32, 0, 60, 24, 0, 0, 1);
        native.distortionModel = "plumb_bob";
        native.distortionCoefficients = std::vector<double>{0.1};

        const dinrail::CameraIntrinsics scaled = transform->transformIntrinsics(native);
        const double scale = 16.0 / 48.0;
        CHECK(scaled.cameraMatrix(0, 0) == Catch::Approx(50 * scale));
        CHECK(scaled.cameraMatrix(1, 1) == Catch::Approx(60 * scale));
        CHECK(scaled.cameraMatrix(0, 2) == Catch::Approx((32 + 0.5 - 8) * scale - 0.5));
        CHECK(scaled.cameraMatrix(1, 2) == Catch::Approx((24 + 0.5) * scale - 0.5));
        CHECK(scaled.distortionModel == native.distortionModel);
        CHECK(scaled.distortionCoefficients == native.distortionCoefficients);
    }

    SECTION("Depth is resized without creating new values")
    {
        const auto transform = ImageStreamTransform::compute({4, 4}, 2, 2);
        REQUIRE(transform);
        cv::Mat depth(4, 4, CV_16UC1, cv::Scalar(0));
        depth.at<std::uint16_t>(0, 0) = 3000;
        depth.at<std::uint16_t>(1, 1) = 1000;
        cv::Mat resized;
        REQUIRE(transform->apply(depth, resized, true));
        REQUIRE(resized.size() == cv::Size(2, 2));
        for (int i = 0; i < 4; ++i)
        {
            const std::uint16_t value = resized.at<std::uint16_t>(i / 2, i % 2);
            CHECK((value == 0 || value == 3000 || value == 1000));
        }
        CHECK_FALSE(transform->apply(cv::Mat(2, 2, CV_16UC1), resized, true));
    }
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::Protocol", "[yarp::dev]")
{
    using namespace dinrail::multipleimages_livekit;

    SECTION("Requests and replies")
    {
        ConfigureRequest request;
        request.fps = 2.5;
        request.images = {{"rgb", 640, 480}, {"depth", 0, 0}};
        ConfigureRequest decodedRequest;
        REQUIRE(decode(encode(request), decodedRequest));
        REQUIRE(decodedRequest.images.size() == 2);
        CHECK(decodedRequest.images[0].name == "rgb");
        CHECK(decodedRequest.images[0].width == 640);
        CHECK(decodedRequest.fps == 2.5);

        ConfigureReply reply;
        reply.images = {{"depth", dinrail::ImageFormat::DEPTH16, 32, 24, "c/depth/depth"}};
        reply.fps = 12.5;
        ConfigureReply decodedReply;
        REQUIRE(decode(encode(reply), decodedReply));
        CHECK(decodedReply.status == dinrail::StatusCode::Ok);
        CHECK(decodedReply.fps == 12.5);
        REQUIRE(decodedReply.images.size() == 1);
        CHECK(decodedReply.images[0].format == dinrail::ImageFormat::DEPTH16);
        CHECK(decodedReply.images[0].track == "c/depth/depth");

        ConfigureReply rejected;
        rejected.status = dinrail::StatusCode::ResourceExhausted;
        rejected.message = "no room";
        REQUIRE(decode(encode(rejected), decodedReply));
        CHECK(decodedReply.status == dinrail::StatusCode::ResourceExhausted);
        CHECK(decodedReply.message == "no room");
    }

    SECTION("Stamps have the resolution of a microsecond")
    {
        const dinrail::Stamp stamp{1234567890123ns, -4};
        CHECK(stampTimeUs(stamp) == 1234567890);
        const dinrail::Stamp restored = stampFromWire(stamp.sequenceNumber, stampTimeUs(stamp));
        CHECK(restored.time == 1234567890000ns);
        CHECK(restored.sequenceNumber == -4);
        CHECK(stampTimeUs(dinrail::Stamp{-5ns, 1}) == 0);
    }

    SECTION("Malformed messages are rejected")
    {
        ConfigureRequest request;
        CHECK_FALSE(decode("", request));
        CHECK_FALSE(decode("[1, 2]", request));
        CHECK_FALSE(decode(R"({"version": 99, "images": []})", request));
        CHECK_FALSE(decode(R"({"version": 4, "fps": 10, "images": [{"name": "rgb"}]})", request));
    }

    SECTION("Depth frames")
    {
        dinrail::Stamp stamp;
        cv::Mat decoded;

        // A smooth image with holes and the extreme values is compressed without loss
        cv::Mat depth(48, 64, CV_16UC1);
        for (int row = 0; row < depth.rows; ++row)
        {
            for (int col = 0; col < depth.cols; ++col)
            {
                depth.at<std::uint16_t>(row, col)
                    = col < 10 ? 0 : static_cast<std::uint16_t>(1000 + 3 * col + row);
            }
        }
        depth.at<std::uint16_t>(20, 30) = 1;
        depth.at<std::uint16_t>(20, 31) = 65535;
        depth.at<std::uint16_t>(20, 32) = 1;
        const dinrail::Stamp sent{42'000'000ns, 7};
        std::vector<std::uint8_t> payload = encodeDepthFrame(sent, depth);
        REQUIRE_FALSE(payload.empty());
        CHECK(payload.size() < 20 + depth.total() * sizeof(std::uint16_t) / 3);
        REQUIRE(decodeDepthFrame(payload, stamp, decoded));
        // The stamp is in the same frame as the pixels
        CHECK(stamp.time == sent.time);
        CHECK(stamp.sequenceNumber == 7);
        CHECK(sameImage(depth, decoded));
        CHECK(decodeDepthFrame(payload, stamp, decoded, cv::Size(64, 48)));

        // Noise does not compress, but it is still lossless
        cv::Mat noise(7, 9, CV_16UC1);
        cv::RNG rng(1234);
        rng.fill(noise, cv::RNG::UNIFORM, 0, 65536);
        REQUIRE(decodeDepthFrame(encodeDepthFrame(sent, noise), stamp, decoded));
        CHECK(sameImage(noise, decoded));

        // An image without measurements is tiny
        const cv::Mat empty = cv::Mat::zeros(480, 640, CV_16UC1);
        payload = encodeDepthFrame(sent, empty);
        CHECK(payload.size() < 30);
        REQUIRE(decodeDepthFrame(payload, stamp, decoded));
        CHECK(sameImage(empty, decoded));

        payload = encodeDepthFrame(sent, depth);
        SECTION("Truncated frames are rejected")
        {
            payload.pop_back();
            payload.pop_back();
            CHECK_FALSE(decodeDepthFrame(payload, stamp, decoded));
            CHECK_FALSE(decodeDepthFrame({}, stamp, decoded));
        }

        SECTION("An unexpected size is rejected")
        {
            CHECK_FALSE(decodeDepthFrame(payload, stamp, decoded, cv::Size(32, 24)));
        }

        SECTION("Invalid streams are rejected")
        {
            // Header with a stamp of 0, and the given size
            const auto frame = [](std::uint8_t width, std::uint8_t height, auto... stream) {
                return std::vector<
                    std::uint8_t>{0, 0, 0,      0, 0, 0,     0,
                                  0, 0, 0,      0, 0, width, 0,
                                  0, 0, height, 0, 0, 0,     static_cast<std::uint8_t>(stream)...};
            };
            // A 1x1 image whose only pixel would have the value -1
            CHECK_FALSE(decodeDepthFrame(frame(1, 1, 0x10, 0x01), stamp, decoded));
            // The stream ends before the image
            CHECK_FALSE(decodeDepthFrame(frame(4, 4, 0x00), stamp, decoded));
            // An image that does not have the expected size, described by a few bytes
            CHECK_FALSE(decodeDepthFrame(frame(255, 255, 0x00), stamp, decoded, cv::Size(64, 48)));
            // A stamp that is not a time
            std::vector<std::uint8_t> far = frame(1, 1, 0x00, 0x00);
            far[11] = 0xFF;
            CHECK_FALSE(decodeDepthFrame(far, stamp, decoded));
        }
    }
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::Streaming", "[yarp::dev]")
{
    Setup setup;
    auto client = setup.openClient("client_a", kTwoImages);
    REQUIRE(client);

    std::vector<std::string> names;
    REQUIRE(client->getImageNames(names).ok());
    CHECK(names == std::vector<std::string>{"rgb", "depth"});

    dinrail::MultipleImagesData data;
    SECTION("Nothing is received before the first cycle")
    {
        REQUIRE(client->getImages(data).ok());
        REQUIRE(data.images.size() == 2);
        CHECK(data.images.at("rgb").status.state() == dinrail::ImageState::MISSING);
        CHECK(data.images.at("depth").status.state() == dinrail::ImageState::MISSING);
    }

    SECTION("Images set in the camera are received with the requested size")
    {
        setup.step(0ms);
        REQUIRE(client->getImages(data).ok());
        CHECK(data.allImagesValid());
        CHECK(data.stamp.time == setup.cameraTime());
        CHECK(data.stamp.sequenceNumber == setup.sequence());

        const dinrail::ImageSample& rgb = data.images.at("rgb");
        CHECK(rgb.stamp.time == setup.cameraTime());
        REQUIRE(dinrail::hasImageFormat(rgb.image, dinrail::ImageFormat::BGR8));
        CHECK(rgb.image.size() == cv::Size(32, 24));
        CHECK(rgb.image.at<cv::Vec3b>(5, 7) == cv::Vec3b(10 + setup.sequence(), 20, 30));

        const dinrail::ImageSample& depth = data.images.at("depth");
        REQUIRE(dinrail::hasImageFormat(depth.image, dinrail::ImageFormat::DEPTH16));
        CHECK(sameImage(depth.image, setup.camera().depthImage()));
    }

    SECTION("The images are sent together at the requested rate")
    {
        setup.step(0ms);
        REQUIRE(client->getImages(data).ok());
        const auto firstStamp = data.stamp.time;

        // They are not due yet.
        setup.step(20ms);
        REQUIRE(client->getImages(data).ok());
        CHECK(data.stamp.time == firstStamp);
        CHECK(data.allImagesValid());

        // Both are due, and they have the same stamp
        setup.step(80ms);
        REQUIRE(client->getImages(data).ok());
        CHECK(data.allImagesValid());
        CHECK(data.stamp.time == setup.cameraTime());
        CHECK(data.images.at("rgb").stamp.time == setup.cameraTime());
        CHECK(data.images.at("depth").stamp.time == setup.cameraTime());
    }

    SECTION("Without a rate the maximum one of the server is used")
    {
        auto fast = setup.openClient("client_b", "(images (rgb))");
        REQUIRE(fast);
        setup.step(0ms);
        REQUIRE(fast->getImages(data).ok());
        const auto firstStamp = data.stamp.time;

        // The server runs every 33 ms, and so does the client without a rate
        setup.step(33ms);
        REQUIRE(fast->getImages(data).ok());
        CHECK(data.stamp.time == setup.cameraTime());
        CHECK(data.stamp.time > firstStamp);
        // The client at 10 Hz does not receive it yet
        REQUIRE(client->getImages(data).ok());
        CHECK(data.stamp.time == firstStamp);
    }

    SECTION("An image that the camera does not provide is not sent")
    {
        setup.step(0ms);
        REQUIRE(client->getImages(data).ok());
        const auto firstStamp = data.stamp.time;
        const cv::Mat firstDepth = data.images.at("depth").image.clone();

        // Both are due, but the depth is missing, so the client keeps the previous one
        setup.step(200ms, dinrail::ImageState::MISSING);
        REQUIRE(client->getImages(data).ok());
        CHECK(data.stamp.time == setup.cameraTime());
        CHECK(data.images.at("rgb").status.state() == dinrail::ImageState::VALID);
        CHECK(data.images.at("depth").status.state() == dinrail::ImageState::NOT_SYNCHRONIZED);
        CHECK(data.images.at("depth").stamp.time == firstStamp);
        CHECK(sameImage(data.images.at("depth").image, firstDepth));

        // When the camera provides it again, it is sent again
        setup.step(200ms);
        REQUIRE(client->getImages(data).ok());
        CHECK(data.allImagesValid());
    }

    SECTION("Calibration follows the requested size")
    {
        dinrail::CameraIntrinsics intrinsics;
        REQUIRE(client->getImageIntrinsics("rgb", intrinsics).ok());
        CHECK(intrinsics.cameraMatrix(0, 0) == Catch::Approx(25.0));
        CHECK(intrinsics.cameraMatrix(1, 1) == Catch::Approx(30.0));
        CHECK(intrinsics.cameraMatrix(0, 2) == Catch::Approx((32 + 0.5) * 0.5 - 0.5));
        CHECK(intrinsics.cameraMatrix(1, 2) == Catch::Approx((24 + 0.5) * 0.5 - 0.5));
        CHECK(intrinsics.distortionModel == "plumb_bob");
        REQUIRE(intrinsics.distortionCoefficients);
        CHECK(intrinsics.distortionCoefficients->size() == 5);

        REQUIRE(client->getImageIntrinsics("depth", intrinsics).ok());
        CHECK(intrinsics.cameraMatrix(0, 0) == Catch::Approx(50.0));
        CHECK(intrinsics.cameraMatrix(0, 2) == Catch::Approx(32.0));
        CHECK(client->getImageIntrinsics("other", intrinsics).code()
              == dinrail::StatusCode::NotFound);

        std::unordered_map<std::string, std::string> frameNames{{"stale", "stale"}};
        REQUIRE(client->getImagesFrameNames(frameNames).ok());
        CHECK(frameNames
              == std::unordered_map<std::string, std::string>{{"rgb", "rgb_optical"},
                                                              {"depth", "depth_optical"}});

        dinrail::ImagesExtrinsics extrinsics;
        REQUIRE(client->getImagesExtrinsics("base", extrinsics).ok());
        CHECK(extrinsics.stamp.time == 5ns);
        CHECK(extrinsics.transforms.size() == 2);
        CHECK(extrinsics.transforms.at("rgb")(0, 3) == 0.1);
        CHECK(client->getImagesExtrinsics("unknown", extrinsics).code()
              == dinrail::StatusCode::NotFound);
    }
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::BrowserLikeClient", "[yarp::dev]")
{
    using namespace dinrail::multipleimages_livekit;

    Setup setup;
    mock::MockRoom browser(setup.hub, "browser");
    REQUIRE(browser.connect("", "", {}));

    // A client that is not an NWC, as a browser using the RPC of the server
    std::mutex framesMutex;
    cv::Mat depthColors;
    int depthFrames = 0;
    browser.subscribeVideo("robot",
                           "browser/depth",
                           [&](const std::uint8_t* rgba, int width, int height, const auto&) {
                               std::lock_guard<std::mutex> lock(framesMutex);
                               cv::Mat(height, width, CV_8UC4, const_cast<std::uint8_t*>(rgba))
                                   .copyTo(depthColors);
                               ++depthFrames;
                           });
    const auto configure = [&](const ConfigureRequest& request) {
        std::string response;
        REQUIRE(browser.performRpc("robot", kConfigureMethod, encode(request), 1s, response));
        setup.settle();
        ConfigureReply reply;
        REQUIRE(decode(response, reply));
        return reply;
    };

    SECTION("A depth image can be rendered with colors")
    {
        ConfigureRequest request;
        request.fps = 10.0;
        request.images = {{"depth", 0, 0}};
        request.images[0].render = kRenderColormap;
        const ConfigureReply reply = configure(request);
        REQUIRE(reply.status == dinrail::StatusCode::Ok);
        REQUIRE(reply.images.size() == 1);
        CHECK(reply.images[0].format == dinrail::ImageFormat::BGR8);
        CHECK(reply.images[0].track == "browser/depth");
        CHECK(setup.hub.trackNames() == std::vector<std::string>{"browser/depth"});

        setup.step(0ms);
        std::lock_guard<std::mutex> lock(framesMutex);
        REQUIRE(depthFrames == 1);
        REQUIRE(depthColors.size() == cv::Size(kWidth, kHeight));
        // The pixels without measurement are black
        CHECK(depthColors.at<cv::Vec4b>(3, 0) == cv::Vec4b(0, 0, 0, 255));
        // Near values are warm, far values are cold
        const cv::Vec4b near = depthColors.at<cv::Vec4b>(0, 1);
        const cv::Vec4b far = depthColors.at<cv::Vec4b>(40, 1);
        CHECK(near[0] > near[2]);
        CHECK(far[2] > far[0]);
    }

    SECTION("The depth range can be set")
    {
        ConfigureRequest request;
        request.fps = 10.0;
        request.images = {{"depth", 0, 0}};
        request.images[0].render = kRenderColormap;
        request.images[0].rangeMin = 0.0;
        request.images[0].rangeMax = 1100.0;
        REQUIRE(configure(request).status == dinrail::StatusCode::Ok);
        setup.step(0ms);
        std::lock_guard<std::mutex> lock(framesMutex);
        REQUIRE(depthFrames == 1);
        // Everything beyond the end of the range has the same color
        const cv::Vec4b farA = depthColors.at<cv::Vec4b>(40, 1);
        const cv::Vec4b farB = depthColors.at<cv::Vec4b>(30, 6);
        CHECK(farA == farB);
        CHECK(farA != cv::Vec4b(0, 0, 0, 255));
    }

    SECTION("A client with another protocol version is told so")
    {
        std::string response;
        REQUIRE(browser.performRpc("robot",
                                   kConfigureMethod,
                                   R"({"version": 1, "images": []})",
                                   1s,
                                   response));
        ConfigureReply reply;
        REQUIRE(decode(response, reply));
        CHECK(reply.status == dinrail::StatusCode::FailedPrecondition);
        CHECK(reply.message.find("protocol version 1") != std::string::npos);
        CHECK(setup.hub.trackNames().empty());
    }

    SECTION("Invalid rendering is rejected")
    {
        ConfigureRequest request;
        request.fps = 10.0;
        request.images = {{"rgb", 0, 0}};
        request.images[0].render = kRenderColormap;
        CHECK(configure(request).status == dinrail::StatusCode::InvalidArgument);

        request.images = {{"depth", 0, 0}};
        request.images[0].render = "unknown";
        CHECK(configure(request).status == dinrail::StatusCode::InvalidArgument);

        request.images[0].render = kRenderColormap;
        request.images[0].rangeMin = 500.0;
        request.images[0].rangeMax = 100.0;
        CHECK(configure(request).status == dinrail::StatusCode::InvalidArgument);
        CHECK(setup.hub.trackNames().empty());
    }

    SECTION("An empty request stops the streaming")
    {
        ConfigureRequest request;
        request.fps = 10.0;
        request.images = {{"depth", 0, 0}, {"rgb", 0, 0}};
        request.images[0].render = kRenderColormap;
        REQUIRE(configure(request).status == dinrail::StatusCode::Ok);
        CHECK(setup.hub.trackNames().size() == 2);

        const ConfigureReply reply = configure(ConfigureRequest{});
        CHECK(reply.status == dinrail::StatusCode::Ok);
        CHECK(reply.images.empty());
        CHECK(setup.hub.trackNames().empty());

        // Nothing is sent anymore, and the client can ask again
        setup.step(0ms);
        {
            std::lock_guard<std::mutex> lock(framesMutex);
            CHECK(depthFrames == 0);
        }
        CHECK(configure(request).status == dinrail::StatusCode::Ok);
        CHECK(setup.hub.trackNames().size() == 2);
    }
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::StampsTravelWithTheImages", "[yarp::dev]")
{
    using namespace dinrail::multipleimages_livekit;

    yarp::os::Network network;
    mock::MockHub hub;

    // A server that sends the frames when the test wants, to see what the client does when the
    // images that were sent together do not arrive together, or when one of them is lost.
    mock::MockRoom server(hub, "robot");
    REQUIRE(server.connect("", "", {}));
    server.registerRpcHandler(kConfigureMethod, [](const std::string&, const std::string&) {
        ConfigureReply reply;
        reply.fps = 10.0;
        reply.images = {{"rgb", dinrail::ImageFormat::BGR8, 4, 4, "c/rgb"},
                        {"depth", dinrail::ImageFormat::DEPTH16, 4, 4, "c/depth/depth"}};
        return encode(reply);
    });
    auto rgbTrack = server.publishVideoTrack("c/rgb", 4, 4, 10.0);
    auto depthTrack = server.publishDataTrack("c/depth/depth");
    const auto sendRgb = [&](std::chrono::microseconds time, int sequence, std::uint8_t value) {
        const std::vector<std::uint8_t> rgba(4 * 4 * 4, value);
        rgbTrack->pushFrame(rgba.data(), 4, 4, {sequence, static_cast<std::uint64_t>(time.count())});
    };
    const auto sendDepth = [&](std::chrono::microseconds time, int sequence, std::uint16_t value) {
        const cv::Mat depth(4, 4, CV_16UC1, cv::Scalar(value));
        depthTrack->push(encodeDepthFrame(dinrail::Stamp{time, sequence}, depth),
                         static_cast<std::uint64_t>(time.count()));
    };

    DinRailMultipleImagesNWCLiveKit client;
    client.setRoomFactory([&] { return std::make_unique<mock::MockRoom>(hub, "c"); });
    yarp::os::Property config;
    config.fromString("(fps 10) (images (rgb (width 4) (height 4)) (depth (width 4) (height 4))) "
                      "(server_identity robot) (room_name test_room) (url ws://mock) (token t)");
    REQUIRE(client.open(config));

    dinrail::MultipleImagesData data;
    const auto rgbValue = [&] { return data.images.at("rgb").image.at<cv::Vec3b>(0, 0)[0]; };
    const auto depthValue = [&] { return data.images.at("depth").image.at<std::uint16_t>(0, 0); };

    // Only an image was received so far: the other one is missing
    sendRgb(100ms, 1, 10);
    REQUIRE(client.getImages(data).ok());
    CHECK(data.images.at("rgb").status.state() == dinrail::ImageState::VALID);
    CHECK(data.images.at("depth").status.state() == dinrail::ImageState::MISSING);

    sendDepth(100ms, 1, 1000);
    REQUIRE(client.getImages(data).ok());
    CHECK(data.allImagesValid());
    CHECK(data.stamp.time == 100ms);
    CHECK(data.stamp.sequenceNumber == 1);
    CHECK(data.images.at("depth").stamp.sequenceNumber == 1);

    // The next video frame arrives before the depth: the client does not mix them, it keeps
    // the previous set until the depth arrives
    sendRgb(200ms, 2, 20);
    REQUIRE(client.getImages(data).ok());
    CHECK(data.allImagesValid());
    CHECK(data.stamp.time == 100ms);
    CHECK(rgbValue() == 10);
    CHECK(depthValue() == 1000);

    sendDepth(200ms, 2, 2000);
    REQUIRE(client.getImages(data).ok());
    CHECK(data.allImagesValid());
    CHECK(data.stamp.time == 200ms);
    CHECK(data.stamp.sequenceNumber == 2);
    CHECK(rgbValue() == 20);
    CHECK(depthValue() == 2000);

    // A frame that is sent again does not change the set
    sendDepth(200ms, 2, 2000);
    REQUIRE(client.getImages(data).ok());
    CHECK(data.allImagesValid());

    // The depth is lost: after a while the newest video frame is returned, and the client says
    // that the depth is not synchronized, with its own stamp
    sendRgb(300ms, 3, 30);
    sendRgb(400ms, 4, 40);
    REQUIRE(client.getImages(data).ok());
    CHECK(data.stamp.time == 400ms);
    CHECK(data.images.at("rgb").status.state() == dinrail::ImageState::VALID);
    CHECK(rgbValue() == 40);
    CHECK(data.images.at("depth").status.state() == dinrail::ImageState::NOT_SYNCHRONIZED);
    CHECK(data.images.at("depth").stamp.time == 200ms);
    CHECK(depthValue() == 2000);

    // And everything is synchronized again when it comes back
    sendDepth(500ms, 5, 5000);
    sendRgb(500ms, 5, 50);
    REQUIRE(client.getImages(data).ok());
    CHECK(data.allImagesValid());
    CHECK(data.stamp.time == 500ms);
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::SourceDescription", "[yarp::dev]")
{
    Setup setup;
    setup.step(0ms);

    const auto description = setup.server().describeSource();
    REQUIRE(description.attached);
    CHECK(description.maxFps == Catch::Approx(30.0));
    CHECK(description.stamp.time == setup.cameraTime());
    REQUIRE(description.images.size() == 2);
    CHECK(description.images[0].name == "rgb");
    CHECK(description.images[0].format == dinrail::ImageFormat::BGR8);
    CHECK(description.images[0].width == kWidth);
    CHECK(description.images[0].height == kHeight);
    CHECK(description.images[0].state == dinrail::ImageState::VALID);
    CHECK(description.images[1].name == "depth");
    CHECK(description.images[1].format == dinrail::ImageFormat::DEPTH16);

    setup.server().detach();
    CHECK_FALSE(setup.server().describeSource().attached);
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::MultipleClients", "[yarp::dev]")
{
    Setup setup;
    auto small = setup.openClient("client_a", "(fps 10) (images (rgb (width 32) (height 24)))");
    auto full
        = setup.openClient("client_b", "(fps 30) (images (rgb) (depth (width 32) (height 24)))");
    REQUIRE(small);
    REQUIRE(full);

    CHECK(setup.hub.trackNames()
          == std::vector<std::string>{"client_a/rgb", "client_b/depth/depth", "client_b/rgb"});

    setup.step(0ms);
    dinrail::MultipleImagesData smallData;
    dinrail::MultipleImagesData fullData;
    REQUIRE(small->getImages(smallData).ok());
    REQUIRE(full->getImages(fullData).ok());

    CHECK(smallData.images.size() == 1);
    CHECK(smallData.images.at("rgb").image.size() == cv::Size(32, 24));
    CHECK(fullData.images.size() == 2);
    CHECK(fullData.images.at("rgb").image.size() == cv::Size(kWidth, kHeight));
    CHECK(fullData.images.at("depth").image.size() == cv::Size(32, 24));
    CHECK(fullData.allImagesValid());

    // A client does not have access to the calibration of the images that it did not request.
    dinrail::CameraIntrinsics intrinsics;
    CHECK(small->getImageIntrinsics("depth", intrinsics).code() == dinrail::StatusCode::NotFound);

    // The faster client gets the new frames while the slower one is not due yet.
    setup.step(40ms);
    REQUIRE(small->getImages(smallData).ok());
    REQUIRE(full->getImages(fullData).ok());
    CHECK(smallData.stamp.time < fullData.stamp.time);

    // Leaving the room frees the tracks of the client.
    small->close();
    setup.settle();
    CHECK(setup.hub.trackNames()
          == std::vector<std::string>{"client_b/depth/depth", "client_b/rgb"});
    full->close();
    setup.settle();
    CHECK(setup.hub.trackNames().empty());
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::Rejections", "[yarp::dev]")
{
    SECTION("Invalid requests")
    {
        Setup setup;
        CHECK_FALSE(setup.openClient("c", "(fps 10) (images (unknown))"));
        CHECK_FALSE(setup.openClient("c", "(fps 10) (images (rgb (width 128) (height 96)))"));
        CHECK_FALSE(setup.openClient("c", "(fps 100) (images (rgb))"));
        CHECK_FALSE(setup.openClient("c", "(fps 10) (images (rgb (width 32)))"));
        CHECK_FALSE(setup.openClient("c", "(fps 0) (images (rgb))"));
        CHECK_FALSE(setup.openClient("c", "(fps -5) (images (rgb))"));
        CHECK_FALSE(setup.openClient("c", "(fps 10) (images (rgb (fps 10)))"));
        CHECK_FALSE(setup.openClient("c", "(fps 10) (images (rgb) (rgb))"));
        CHECK_FALSE(setup.openClient("c", "(fps 10)"));
        CHECK(setup.hub.trackNames().empty());
        CHECK(setup.openClient("c", "(fps 10) (images (rgb))"));
    }

    SECTION("Unknown server")
    {
        Setup setup;
        auto client = std::make_unique<DinRailMultipleImagesNWCLiveKit>();
        client->setRoomFactory([&] { return std::make_unique<mock::MockRoom>(setup.hub, "c"); });
        yarp::os::Property config;
        config.fromString("(fps 10) (images (rgb))");
        config.put("url", "ws://mock");
        config.put("token", "mock_token");
        config.put("server_identity", "nobody");
        CHECK_FALSE(client->open(config));
    }

    SECTION("Wrong room")
    {
        Setup setup;
        setup.hub.roomName = "another_room";
        CHECK_FALSE(setup.openClient("c", "(fps 10) (images (rgb))"));
    }

    SECTION("Maximum number of clients")
    {
        Setup setup("(max_clients 1)");
        auto first = setup.openClient("a", "(fps 10) (images (rgb))");
        REQUIRE(first);
        CHECK_FALSE(setup.openClient("b", "(fps 10) (images (rgb))"));
        first->close();
        setup.settle();
        CHECK(setup.openClient("b", "(fps 10) (images (rgb))"));
    }

    SECTION("Maximum pixel rate")
    {
        Setup setup("(max_total_pixel_rate 100000)");
        auto first = setup.openClient("a", "(fps 30) (images (rgb))");
        REQUIRE(first);
        CHECK_FALSE(setup.openClient("b", "(fps 30) (images (rgb))"));
        CHECK(setup.openClient("b", "(fps 30) (images (rgb (width 16) (height 12)))"));
    }
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::Tokens", "[yarp::dev]")
{
    yarp::os::Network network;
    mock::MockHub hub;
    const auto isJwt
        = [](const std::string& token) { return std::count(token.begin(), token.end(), '.') == 2; };
    const auto openServer
        = [&](DinRailMultipleImagesNWSLiveKit& server, const std::string& params) {
              server.setRoomFactory([&] { return std::make_unique<mock::MockRoom>(hub, "robot"); });
              yarp::os::Property config;
              config.fromString(params);
              return server.open(config);
          };

    SECTION("The token is created from the credentials")
    {
        DinRailMultipleImagesNWSLiveKit server;
        REQUIRE(openServer(server, "(url ws://livekit.example) (api_key key) (api_secret secret)"));
        CHECK(isJwt(hub.tokenOf("robot")));
        server.close();
    }

    SECTION("The development credentials are used for a local server")
    {
        DinRailMultipleImagesNWSLiveKit server;
        REQUIRE(openServer(server, "(url ws://127.0.0.1:7880)"));
        CHECK(isJwt(hub.tokenOf("robot")));
        server.close();
    }

    SECTION("The given token is used as it is")
    {
        DinRailMultipleImagesNWSLiveKit server;
        REQUIRE(openServer(server, "(url ws://livekit.example) (token given_token)"));
        CHECK(hub.tokenOf("robot") == "given_token");
        server.close();
    }

    SECTION("No credentials for a remote server")
    {
        DinRailMultipleImagesNWSLiveKit server;
        CHECK_FALSE(openServer(server, "(url ws://livekit.example)"));
        CHECK(hub.tokenOf("robot").empty());
    }

    SECTION("The client creates its token")
    {
        Setup setup;
        auto client = std::make_unique<DinRailMultipleImagesNWCLiveKit>();
        client->setRoomFactory([&] { return std::make_unique<mock::MockRoom>(setup.hub, "c"); });
        yarp::os::Property config;
        config.fromString("(fps 10) (images (rgb)) (room_name test_room) (url ws://127.0.0.1:7880) "
                          "(identity c) (server_identity robot)");
        REQUIRE(client->open(config));
        CHECK(isJwt(setup.hub.tokenOf("c")));
    }
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::Reconnection", "[yarp::dev]")
{
    Setup setup;
    auto client = setup.openClient("client_a", kTwoImages);
    REQUIRE(client);
    setup.step(0ms);

    dinrail::MultipleImagesData data;
    REQUIRE(client->getImages(data).ok());
    REQUIRE(data.allImagesValid());

    SECTION("The server restarts")
    {
        setup.server().close();
        CHECK(client->getImages(data).code() == dinrail::StatusCode::Unavailable);

        // The client sends its request again when the server is back.
        REQUIRE(setup.openServer());
        REQUIRE(waitFor([&] {
            setup.step(200ms);
            return client->getImages(data).ok() && data.allImagesValid()
                   && data.stamp.time == setup.cameraTime();
        }));
    }

    SECTION("The client reconnects")
    {
        const auto trackSids = [&] {
            std::set<std::string> sids;
            for (const mock::TrackInfo& track : setup.hub.tracks())
            {
                sids.insert(track.sid);
            }
            return sids;
        };
        const std::set<std::string> before = trackSids();
        REQUIRE(before.size() == 2);

        for (mock::MockRoom* room : setup.hub.rooms())
        {
            if (room->localIdentity() == "client_a")
            {
                room->simulateReconnection();
            }
        }

        // The request is sent again, so the server publishes new tracks for the client.
        REQUIRE(waitFor([&] {
            const std::set<std::string> after = trackSids();
            return after.size() == 2 && after != before;
        }));
        // A frame sent before the client processes the reply is dropped, so keep producing them.
        REQUIRE(waitFor([&] {
            setup.step(200ms);
            return client->getImages(data).ok() && data.allImagesValid()
                   && data.stamp.time == setup.cameraTime();
        }));
    }
}
