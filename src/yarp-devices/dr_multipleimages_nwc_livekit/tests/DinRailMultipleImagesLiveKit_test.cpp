// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "DepthPacking.h"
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

#include <livekit/livekit.h>

#include <opencv2/core.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <future>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <set>
#include <stdexcept>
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
    explicit Setup(const std::string& serverParameters = "", bool extraImages = false)
        : m_serverParameters(serverParameters)
        , m_camera(kWidth, kHeight, false, extraImages)
    {
        m_server.setClock([this] { return m_now; });
        m_server.setPacedDepth(false);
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
    void step(std::chrono::nanoseconds elapsed,
              dinrail::ImageState depthState = dinrail::ImageState::VALID)
    {
        m_now += elapsed;
        m_cameraTime += elapsed;
        m_camera.acquire(m_cameraTime, ++m_sequence, depthState);
        m_server.run();
    }

    // Let the time pass without a new image from the camera
    void idle(std::chrono::milliseconds elapsed)
    {
        m_now += elapsed;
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
    SimulatedCamera m_camera;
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

    REQUIRE(client.close());
    REQUIRE(client.open(clientConfig));
    REQUIRE(waitFor(allReceived));
    REQUIRE(client.close());
    REQUIRE(server.close());

    // initialize() returns true only if the last device shut down the SDK.
    const bool initialized = livekit::initialize(livekit::LogLevel::Warn);
    livekit::shutdown();
    REQUIRE(initialized);

    REQUIRE(server.open(serverConfig));
    REQUIRE(server.close());
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::ByteStreamFailures", "[.livekit_server]")
{
    using namespace dinrail::livekit_transport;
    constexpr const char* topic = "test_depth_stream";
    const char* url = std::getenv("LIVEKIT_URL");
    const char* senderToken = std::getenv("LIVEKIT_SERVER_TOKEN");
    const char* senderIdentity = std::getenv("LIVEKIT_SERVER_IDENTITY");
    const char* receiverToken = std::getenv("LIVEKIT_CLIENT_TOKEN");
    REQUIRE(url);
    REQUIRE(senderToken);
    REQUIRE(senderIdentity);
    REQUIRE(receiverToken);

    std::atomic<int> delivered{0};
    std::atomic<bool> receivedValid{false};
    auto receiver = createSdkRoom();
    REQUIRE(receiver->connect(url, receiverToken, {}));
    receiver->subscribeData(senderIdentity, topic, [&](const auto& payload, auto timestamp) {
        if (payload == std::vector<std::uint8_t>{2})
        {
            throw std::runtime_error("Test delivery failure");
        }
        ++delivered;
        if (payload == std::vector<std::uint8_t>{3} && timestamp == 42)
        {
            receivedValid = true;
        }
    });

    livekit::Room sender;
    REQUIRE(sender.connect(url, senderToken, {}));
    const auto participant = sender.localParticipant().lock();
    REQUIRE(participant);
    livekit::StreamByteOptions options;
    options.destination_identities = {receiver->localIdentity()};
    auto interrupted = participant->streamBytes(topic, options);
    interrupted->write(std::vector<std::uint8_t>{1});
    interrupted->close("test interruption");

    livekit::SendByteOptions message;
    message.destination_identities = options.destination_identities;
    message.attributes["ts"] = "42invalid";
    participant->sendBytes({1}, topic, message);
    message.attributes["ts"] = "42";
    participant->sendBytes({2}, topic, message);
    participant->sendBytes({3}, topic, message);
    REQUIRE(waitFor([&] { return receivedValid.load(); }));
    CHECK(delivered.load() == 1);

    auto stalled = participant->streamBytes(topic, options);
    stalled->write(std::vector<std::uint8_t>{1});
    std::this_thread::sleep_for(100ms);
    auto unsubscribe = std::async(std::launch::async, [&] { receiver->unsubscribeAll(); });
    const auto stopped = unsubscribe.wait_for(2s);
    stalled->close();
    unsubscribe.get();
    CHECK(stopped == std::future_status::ready);
    CHECK(delivered.load() == 1);
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::LossyDepthReport", "[.livekit_lossy_report]")
{
    // Manual measurement with the real LiveKit SDK and `livekit-server --dev`, with the default
    // tokens. LOSSY_WIDTH, LOSSY_HEIGHT, LOSSY_BITRATE (kbps, 0 for the default of the server) and
    // LOSSY_SECONDS can be set, and so can LOSSY_CODEC (vp8, vp9, h264, h265 or av1), LOSSY_FPS and
    // LOSSY_ENCODING (`lossy` or `lossless`). It prints the rate and the error of the received
    // depth. To measure with the server and the client in different processes, as it happens in
    // practice, run it twice with LOSSY_ROLE set to `server` and to `client`.
    const auto number = [](const char* name, int fallback) {
        const char* value = std::getenv(name);
        return value != nullptr ? std::atoi(value) : fallback;
    };
    const int width = number("LOSSY_WIDTH", 640);
    const int height = number("LOSSY_HEIGHT", 480);
    const int seconds = number("LOSSY_SECONDS", 10);

    // The scene depends on the sequence number, so the received image can be compared with it
    const auto makeScene = [&](int sequence) {
        cv::Mat depth(height, width, CV_16UC1, cv::Scalar(0));
        const auto set = [&](int row, int col, double z) {
            depth.at<std::uint16_t>(row, col)
                = static_cast<std::uint16_t>(std::clamp(z, 0.0, 65535.0));
        };
        cv::RNG rng(sequence);
        for (int row = 0; row < height; ++row)
        {
            for (int col = 0; col < width; ++col)
            {
                double z = 0.0;
                switch (sequence % 6)
                {
                case 0: // a floor that gets far at the top
                    z = 8000.0 - 7400.0 * row / height;
                    break;
                case 1: // something very close in front of the camera
                    z = 500.0;
                    break;
                case 2: // everything far
                    z = 12000.0 - 2000.0 * col / width;
                    break;
                case 3: // almost nothing
                    z = (row < 20 && col < 20) ? 1500.0 : 0.0;
                    break;
                case 4: // a box on a floor, with a hole
                    z = (row > height / 4 && row < height / 2 && col > width / 3 && col < width / 2)
                            ? 1000.0
                            : 8000.0 - 7400.0 * row / height;
                    if (row > height / 2 && row < height / 2 + 30 && col < width / 4)
                    {
                        z = 0.0;
                    }
                    break;
                default: // waves
                    z = 2500.0 + 1700.0 * std::sin(col / 6.0) * std::cos(row / 9.0);
                    break;
                }
                if (z > 0.0)
                {
                    z += rng.gaussian(0.001 * z);
                }
                set(row, col, z);
            }
        }
        return depth;
    };

    std::vector<cv::Mat> scenes;
    for (int i = 0; i < 6; ++i)
    {
        scenes.push_back(makeScene(i));
    }
    const auto scene = [&](int sequence) -> const cv::Mat& { return scenes[sequence % 6]; };

    // The cost of the packing, that runs in the thread of the server and in the one of the video
    {
        const dinrail::multipleimages_livekit::DepthPacking packing;
        cv::Mat y, u, v, unpacked;
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 10; ++i)
        {
            packing.pack(scenes[0], y, u, v);
        }
        const auto t1 = std::chrono::steady_clock::now();
        for (int i = 0; i < 10; ++i)
        {
            packing.unpack(y, u, v, unpacked);
        }
        const auto t2 = std::chrono::steady_clock::now();
        std::printf("pack %.2f ms, unpack %.2f ms\n",
                    std::chrono::duration<double, std::milli>(t1 - t0).count() / 10,
                    std::chrono::duration<double, std::milli>(t2 - t1).count() / 10);
    }

    yarp::os::Network network;
    SimulatedCamera camera(width, height);
    camera.setDepthGenerator([&](int sequence) { return scene(sequence).clone(); });

    std::atomic<bool> running{true};
    std::thread producer([&] {
        auto next = std::chrono::steady_clock::now();
        for (int sequence = 1; running; ++sequence)
        {
            camera.acquire(std::chrono::steady_clock::now().time_since_epoch(), sequence);
            next += 33333us;
            std::this_thread::sleep_until(next);
        }
    });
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
    serverConfig.put("url", "ws://127.0.0.1:7880");
    serverConfig.put("fps", 30.0);
    serverConfig.put("depth_video_bitrate", number("LOSSY_BITRATE", 0));
    serverConfig.put("max_total_pixel_rate", 1000000000);
    if (const char* codec = std::getenv("LOSSY_CODEC"))
    {
        serverConfig.put("video_codec", codec);
    }
    const char* roleEnv = std::getenv("LOSSY_ROLE");
    const std::string role = roleEnv != nullptr ? roleEnv : "both";
    if (role != "client")
    {
        REQUIRE(server.open(serverConfig));
        REQUIRE(server.attach(&camera.driver()));
    }
    if (role == "server")
    {
        std::this_thread::sleep_for(std::chrono::seconds(seconds + 16));
        server.close();
        return;
    }

    DinRailMultipleImagesNWCLiveKit client;
    yarp::os::Property clientConfig;
    const char* encoding = std::getenv("LOSSY_ENCODING");
    clientConfig.fromString("(fps " + std::to_string(number("LOSSY_FPS", 30))
                            + ") (images (depth (encoding "
                            + std::string(encoding != nullptr ? encoding : "lossy") + ")))");
    clientConfig.put("url", "ws://127.0.0.1:7880");
    clientConfig.put("server_identity", "robot");
    REQUIRE(client.open(clientConfig));

    // The images are only collected while receiving, as the analysis is slower than the stream
    std::set<int> sequences;
    std::vector<std::pair<int, cv::Mat>> samples;
    const auto start = std::chrono::steady_clock::now();
    const auto warmup = start + 3s;
    dinrail::MultipleImagesData data;
    int steady = 0;
    while (std::chrono::steady_clock::now() < start + std::chrono::seconds(seconds + 3))
    {
        std::this_thread::sleep_for(1ms);
        if (!client.getImages(data).ok() || !data.images.count("depth")
            || data.images.at("depth").status.state() != dinrail::ImageState::VALID)
        {
            continue;
        }
        const int sequence = data.images.at("depth").stamp.sequenceNumber;
        if (!sequences.insert(sequence).second || std::chrono::steady_clock::now() < warmup)
        {
            continue;
        }
        if (steady++ % 4 == 0)
        {
            samples.emplace_back(sequence, data.images.at("depth").image.clone());
        }
    }

    std::map<int, std::vector<double>> rmsOfScene;
    std::map<int, double> worstOfScene;
    int mismatches = 0;
    for (const auto& [sequence, received] : samples)
    {
        const cv::Mat& truth = scene(sequence);
        double sum = 0.0;
        int count = 0;
        double maximum = 0.0;
        for (int row = 0; row < height; ++row)
        {
            for (int col = 0; col < width; ++col)
            {
                const int a = truth.at<std::uint16_t>(row, col);
                const int b = received.at<std::uint16_t>(row, col);
                if ((a == 0) != (b == 0))
                {
                    ++mismatches;
                } else if (a != 0)
                {
                    sum += static_cast<double>(a - b) * (a - b);
                    maximum = std::max(maximum, static_cast<double>(std::abs(a - b)));
                    ++count;
                }
            }
        }
        if (count > 0)
        {
            rmsOfScene[sequence % 6].push_back(std::sqrt(sum / count));
            worstOfScene[sequence % 6] = std::max(worstOfScene[sequence % 6], maximum);
        }
    }
    for (const auto& [index, values] : rmsOfScene)
    {
        std::printf("scene %d: rms %.1f mm, max %.0f mm\n",
                    index,
                    std::accumulate(values.begin(), values.end(), 0.0) / values.size(),
                    worstOfScene[index]);
    }
    std::printf("%dx%d: %.1f fps, %d validity mismatches\n",
                width,
                height,
                static_cast<double>(steady) / seconds,
                mismatches);
    CHECK(steady > 0);
    client.close();
    server.close();
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::RgbRate", "[.livekit_rgb_rate]")
{
    const auto number = [](const char* name, int fallback) {
        const char* value = std::getenv(name);
        return value != nullptr ? std::atoi(value) : fallback;
    };
    const int width = number("RATE_WIDTH", 1280);
    const int height = number("RATE_HEIGHT", 720);
    const int fps = number("RATE_FPS", 100);
    const int seconds = number("RATE_SECONDS", 8);
    const char* roleEnv = std::getenv("RATE_ROLE");
    const std::string role = roleEnv != nullptr ? roleEnv : "both";
    const char* codecEnv = std::getenv("RATE_CODEC");
    const bool pattern = number("RATE_PATTERN", 1) != 0;

    yarp::os::Network network;
    SimulatedCamera camera(width, height, pattern);
    std::atomic<bool> running{true};
    std::thread producer([&] {
        for (int sequence = 1; running && !pattern; ++sequence)
        {
            camera.acquire(std::chrono::steady_clock::now().time_since_epoch(), sequence);
            std::this_thread::sleep_for(2ms);
        }
    });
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
    if (role != "client")
    {
        {
        }
        yarp::os::Property serverConfig;
        serverConfig.put("url", "ws://127.0.0.1:7880");
        serverConfig.put("fps", static_cast<double>(fps));
        serverConfig.put("max_total_pixel_rate", 1000000000);
        if (codecEnv != nullptr)
        {
            serverConfig.put("video_codec", codecEnv);
        }
        REQUIRE(server.open(serverConfig));
        REQUIRE(server.attach(&camera.driver()));
    }
    if (role == "server")
    {
        std::this_thread::sleep_for(std::chrono::seconds(seconds + 12));
        server.close();
        return;
    }

    DinRailMultipleImagesNWCLiveKit client;
    yarp::os::Property clientConfig;
    clientConfig.fromString("(fps " + std::to_string(fps) + ") (images (rgb))");
    clientConfig.put("url", "ws://127.0.0.1:7880");
    clientConfig.put("server_identity", "robot");
    REQUIRE(client.open(clientConfig));

    std::set<std::int64_t> stamps;
    dinrail::MultipleImagesData data;
    const auto start = std::chrono::steady_clock::now();
    const auto warmup = start + 3s;
    int steady = 0;
    while (std::chrono::steady_clock::now() < start + std::chrono::seconds(seconds + 3))
    {
        std::this_thread::sleep_for(500us);
        if (!client.getImages(data).ok() || !data.images.count("rgb")
            || data.images.at("rgb").status.state() != dinrail::ImageState::VALID)
        {
            continue;
        }
        const auto time = data.images.at("rgb").stamp.time.count();
        if (stamps.insert(time).second && std::chrono::steady_clock::now() >= warmup)
        {
            ++steady;
        }
    }
    std::printf("%dx%d requested %d Hz: received %.1f fps\n",
                width,
                height,
                fps,
                static_cast<double>(steady) / seconds);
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

    SECTION("Depth chunks")
    {
        // Put the chunks together, leaving without measurement the pixels of the chunks that are
        // not in the list
        const auto assemble = [](const std::vector<std::vector<std::uint8_t>>& chunks,
                                 const cv::Size& size,
                                 const std::set<std::size_t>& lost,
                                 std::vector<dinrail::Stamp>& stamps) {
            cv::Mat image = cv::Mat::zeros(size, CV_16UC1);
            for (std::size_t i = 0; i < chunks.size(); ++i)
            {
                DepthChunk header;
                REQUIRE(readDepthChunkHeader(chunks[i], header));
                CHECK(header.width == static_cast<std::uint32_t>(size.width));
                CHECK(header.height == static_cast<std::uint32_t>(size.height));
                stamps.push_back(header.stamp);
                if (lost.count(i) == 0)
                {
                    REQUIRE(decodeDepthChunkPixels(chunks[i],
                                                   header,
                                                   image.ptr<std::uint16_t>(0) + header.start));
                }
            }
            return image;
        };
        std::vector<dinrail::Stamp> stamps;
        const dinrail::Stamp sent{42'000'000ns, 7};

        // A smooth image with holes and the extreme values is compressed without loss, in small
        // chunks that cover all the pixels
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
        const auto chunks = encodeDepthChunks(sent, depth, 200);
        REQUIRE(chunks.size() > 5);
        for (const auto& chunk : chunks)
        {
            CHECK(chunk.size() <= 200);
        }
        CHECK(sameImage(depth, assemble(chunks, depth.size(), {}, stamps)));
        // The stamp is in each chunk, together with the pixels
        for (const dinrail::Stamp& stamp : stamps)
        {
            CHECK(stamp.time == sent.time);
            CHECK(stamp.sequenceNumber == 7);
        }

        SECTION("A lost chunk only affects its own pixels")
        {
            stamps.clear();
            const cv::Mat partial = assemble(chunks, depth.size(), {3}, stamps);
            DepthChunk lost;
            REQUIRE(readDepthChunkHeader(chunks[3], lost));
            const cv::Mat flat = partial.reshape(1, 1);
            const cv::Mat expected = depth.reshape(1, 1);
            for (int i = 0; i < flat.cols; ++i)
            {
                const bool inLost = i >= static_cast<int>(lost.start)
                                    && i < static_cast<int>(lost.start + lost.count);
                CHECK(flat.at<std::uint16_t>(i) == (inLost ? 0 : expected.at<std::uint16_t>(i)));
            }
        }

        // Noise does not compress, but it is still lossless and it fits the chunks
        cv::Mat noise(7, 9, CV_16UC1);
        cv::RNG rng(1234);
        rng.fill(noise, cv::RNG::UNIFORM, 0, 65536);
        const auto noiseChunks = encodeDepthChunks(sent, noise, 64);
        for (const auto& chunk : noiseChunks)
        {
            CHECK(chunk.size() <= 64);
        }
        CHECK(sameImage(noise, assemble(noiseChunks, noise.size(), {}, stamps)));

        // An image without measurements is tiny, a smooth one fits the size of a packet
        const cv::Mat empty = cv::Mat::zeros(480, 640, CV_16UC1);
        const auto emptyChunks = encodeDepthChunks(sent, empty, 1000);
        REQUIRE(emptyChunks.size() == 1);
        CHECK(emptyChunks[0].size() < 40);
        CHECK(sameImage(empty, assemble(emptyChunks, empty.size(), {}, stamps)));

        cv::Mat ramp(480, 640, CV_16UC1);
        for (int row = 0; row < ramp.rows; ++row)
        {
            for (int col = 0; col < ramp.cols; ++col)
            {
                ramp.at<std::uint16_t>(row, col)
                    = static_cast<std::uint16_t>(500 + 2 * col + (row % 5) + (col % 7));
            }
        }
        const auto rampChunks = encodeDepthChunks(sent, ramp, 1000);
        for (const auto& chunk : rampChunks)
        {
            CHECK(chunk.size() <= 1000);
        }
        CHECK(sameImage(ramp, assemble(rampChunks, ramp.size(), {}, stamps)));

        SECTION("Invalid chunks are rejected")
        {
            DepthChunk header;
            std::vector<std::uint16_t> pixels(depth.total());

            std::vector<std::uint8_t> truncated = chunks[0];
            REQUIRE(readDepthChunkHeader(truncated, header));
            truncated.pop_back();
            truncated.pop_back();
            CHECK_FALSE(decodeDepthChunkPixels(truncated, header, pixels.data()));
            CHECK_FALSE(readDepthChunkHeader({}, header));

            // Header with a stamp of 0, and the given size and range of pixels
            const auto chunk = [](std::uint8_t width,
                                  std::uint8_t height,
                                  std::uint8_t start,
                                  std::uint8_t count,
                                  auto... stream) {
                return std::vector<std::uint8_t>{0,
                                                 0,
                                                 0,
                                                 0,
                                                 0,
                                                 0,
                                                 0,
                                                 0,
                                                 0,
                                                 0,
                                                 0,
                                                 0,
                                                 width,
                                                 0,
                                                 0,
                                                 0,
                                                 height,
                                                 0,
                                                 0,
                                                 0,
                                                 start,
                                                 0,
                                                 0,
                                                 0,
                                                 count,
                                                 0,
                                                 0,
                                                 0,
                                                 static_cast<std::uint8_t>(stream)...};
            };
            CHECK(readDepthChunkHeader(chunk(4, 4, 2, 6, 0x00), header));
            CHECK(header.start == 2);
            CHECK(header.count == 6);
            CHECK_FALSE(readDepthChunkHeader(chunk(4, 4, 16, 1, 0x00), header)); // after the end
            CHECK_FALSE(readDepthChunkHeader(chunk(4, 4, 10, 7, 0x00), header)); // past the end
            CHECK_FALSE(readDepthChunkHeader(chunk(4, 4, 0, 0, 0x00), header)); // empty
            CHECK_FALSE(readDepthChunkHeader(chunk(0, 4, 0, 1, 0x00), header)); // no size
            // A large image described by a few bytes is accepted by the header (its size is
            // checked by the client), a stamp that is not a time is not
            CHECK(readDepthChunkHeader(chunk(255, 255, 0, 1, 0x00), header));
            std::vector<std::uint8_t> far = chunk(1, 1, 0, 1, 0x00);
            far[11] = 0xFF;
            CHECK_FALSE(readDepthChunkHeader(far, header));

            // A pixel that would have the value -1
            REQUIRE(readDepthChunkHeader(chunk(1, 1, 0, 1, 0x10, 0x01), header));
            CHECK_FALSE(
                decodeDepthChunkPixels(chunk(1, 1, 0, 1, 0x10, 0x01), header, pixels.data()));
            // The stream ends before the pixels
            REQUIRE(readDepthChunkHeader(chunk(4, 4, 0, 16, 0x00), header));
            CHECK_FALSE(decodeDepthChunkPixels(chunk(4, 4, 0, 16, 0x00), header, pixels.data()));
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
        // The video is converted to and from I420, so the colors are not exact
        const cv::Vec3b expectedColor(10 + setup.sequence(), 20, 30);
        for (int channel = 0; channel < 3; ++channel)
        {
            CHECK(std::abs(rgb.image.at<cv::Vec3b>(5, 7)[channel] - expectedColor[channel]) <= 3);
        }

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

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::PacedDepth", "[yarp::dev]")
{
    // The chunks of the depth are spread over the period of the images by another thread
    Setup setup;
    setup.server().setPacedDepth(true);
    auto client = setup.openClient("client_a", kTwoImages);
    REQUIRE(client);

    dinrail::MultipleImagesData data;
    setup.step(0ms);
    REQUIRE(waitFor([&] { return client->getImages(data).ok() && data.allImagesValid(); }));
    CHECK(sameImage(data.images.at("depth").image, setup.camera().depthImage()));
    CHECK(data.stamp.time == setup.cameraTime());

    // The next image is sent too
    setup.step(100ms);
    REQUIRE(waitFor([&] {
        return client->getImages(data).ok() && data.allImagesValid()
               && data.stamp.time == setup.cameraTime();
    }));
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::DepthSendSchedule", "[yarp::dev]")
{
    Setup setup;
    auto client = setup.openClient("client_a", "(fps 25) (images (depth))");
    REQUIRE(client);

    dinrail::MultipleImagesData data;
    constexpr auto serverPeriod = 33333333ns;
    int sent = 0;
    for (int cycle = 0; cycle < 30; ++cycle)
    {
        setup.step(cycle == 0 ? 0ns : serverPeriod);
        REQUIRE(client->getImages(data).ok());
        sent += data.stamp.sequenceNumber == setup.sequence();
    }
    CHECK(sent == 25);

    setup.step(2s);
    REQUIRE(client->getImages(data).ok());
    const auto resumed = setup.sequence();
    CHECK(data.stamp.sequenceNumber == resumed);
    setup.step(10ms);
    REQUIRE(client->getImages(data).ok());
    CHECK(data.stamp.sequenceNumber == resumed);
    setup.step(serverPeriod);
    REQUIRE(client->getImages(data).ok());
    CHECK(data.stamp.sequenceNumber == setup.sequence());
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
        // The pixels without measurement are black, apart from the chroma that is shared with the
        // neighbours in the video
        const cv::Vec4b black = depthColors.at<cv::Vec4b>(3, 0);
        CHECK(std::max({black[0], black[1], black[2]}) < 40);
        // Near values are warm, far values are cold
        const cv::Vec4b near = depthColors.at<cv::Vec4b>(0, 2);
        const cv::Vec4b far = depthColors.at<cv::Vec4b>(40, 2);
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
        const cv::Vec4b farA = depthColors.at<cv::Vec4b>(40, 2);
        const cv::Vec4b farB = depthColors.at<cv::Vec4b>(30, 6);
        for (int channel = 0; channel < 3; ++channel)
        {
            CHECK(std::abs(farA[channel] - farB[channel]) <= 4);
        }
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

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::DepthPacking", "[yarp::dev]")
{
    using namespace dinrail::multipleimages_livekit;

    SECTION("The parameters are checked")
    {
        CHECK_THROWS(DepthPacking(DepthPackingParams{5000.0, 0.0}));
        CHECK_THROWS(DepthPacking(DepthPackingParams{0.0, 2.0}));
        CHECK_THROWS(DepthPacking(DepthPackingParams{5000.0, 200.0}));
        CHECK_THROWS(DepthPacking(DepthPackingParams{5000.0, 0.01}));
        CHECK_THROWS(DepthPacking(DepthPackingParams{5000.0, std::numeric_limits<double>::min()}));
        CHECK_NOTHROW(DepthPacking(DepthPackingParams{5000.0, 1.0}));
        CHECK_THROWS(DepthPacking(DepthPackingParams{}, -1));
    }

    SECTION("The largest code must fit in the encode table")
    {
        const double range = 5000.0;
        const double scaledAngle = range * std::atan2(65535.0, range);
        const DepthPacking atLimit(DepthPackingParams{range, scaledAngle / 65535.0});
        CHECK(atLimit.encode(65535) == 65535);
        CHECK_THROWS(DepthPacking(DepthPackingParams{range, scaledAngle / 65536.0}));
    }

    SECTION("Large depths are not clipped to a fixed angle")
    {
        const DepthPacking shortRange(DepthPackingParams{1000.0, 2.0});
        CHECK(shortRange.decode(shortRange.encode(30000)) == Catch::Approx(30000).margin(2000));
        CHECK(shortRange.decode(shortRange.encode(65535)) == Catch::Approx(65535).margin(5000));
        CHECK(shortRange.decode(shortRange.maxCode() + 1) <= 65535.0);
    }

    SECTION("The number of threads does not change the result")
    {
        cv::Mat depth(37, 53, CV_16UC1);
        cv::randu(depth, 0, 12000);
        cv::Mat y, u, v, unpacked;
        DepthPacking(DepthPackingParams{}, 0).pack(depth, y, u, v);
        DepthPacking(DepthPackingParams{}, 0).unpack(y, u, v, unpacked);
        for (const int threads : {1, 2, 64})
        {
            const DepthPacking other(DepthPackingParams{}, threads);
            cv::Mat y2, u2, v2, unpacked2;
            other.pack(depth, y2, u2, v2);
            other.unpack(y2, u2, v2, unpacked2);
            CHECK(sameImage(y, y2));
            CHECK(sameImage(u, u2));
            CHECK(sameImage(v, v2));
            CHECK(sameImage(unpacked, unpacked2));
        }
    }

    const DepthPacking packing;
    const DepthPackingParams params = packing.params();
    // Quantization step of a depth, that is the error that is allowed even without noise
    const auto step = [&](double depth) {
        return params.stepMm * (1.0 + depth * depth / (params.rangeMm * params.rangeMm));
    };

    SECTION("The codes are monotonic and invalid pixels are kept")
    {
        CHECK(packing.encode(0) == 0);
        CHECK(packing.encode(1) == 1);
        CHECK(packing.encode(65535) == packing.maxCode());
        int previous = 0;
        for (int depth = 1; depth < 65536; ++depth)
        {
            const int code = packing.encode(static_cast<std::uint16_t>(depth));
            REQUIRE(code >= previous);
            previous = code;
            if (depth % 997 == 0)
            {
                CHECK(std::abs(packing.decode(code) - depth) <= step(depth));
            }
        }
        CHECK(packing.decode(0.0) == 0.0);
    }

    // Bands at different distances, from 0.5 m to 12 m, with a gentle slope and holes. The slope
    // of the surfaces is the one of a real scene: a steeper one makes the pixels of a block
    // different from each other, and the precision is the one of the coarse version.
    cv::Mat scene(48, 61, CV_16UC1);
    const std::vector<int> bandDepths{500, 1200, 2500, 5000, 8000, 12000};
    for (int row = 0; row < scene.rows; ++row)
    {
        for (int col = 0; col < scene.cols; ++col)
        {
            const int depth = bandDepths[col / 10] + 2 * (col % 10) + row;
            scene.at<std::uint16_t>(row, col)
                = (row % 11 == 5 && col % 7 < 3) ? 0 : static_cast<std::uint16_t>(depth);
        }
    }
    cv::Mat y, u, v, unpacked;
    packing.pack(scene, y, u, v);
    CHECK(y.size() == scene.size());
    CHECK(u.size() == cv::Size(31, 24));
    CHECK(v.size() == u.size());

    // Error in units of the quantization step of the pixels that are not close to an edge of a
    // band, sorted, and the number of pixels that changed between valid and invalid
    const auto errors
        = [&](const cv::Mat& expected, const cv::Mat& actual, std::vector<double>& relative) {
              relative.clear();
              int validityChanges = 0;
              for (int row = 0; row < expected.rows; ++row)
              {
                  for (int col = 0; col < expected.cols; ++col)
                  {
                      const int a = expected.at<std::uint16_t>(row, col);
                      const int b = actual.at<std::uint16_t>(row, col);
                      if ((a == 0) != (b == 0))
                      {
                          ++validityChanges;
                      } else if (a != 0 && col % 10 >= 2 && col % 10 <= 7)
                      {
                          relative.push_back(std::abs(a - b) / step(a));
                      }
                  }
              }
              std::sort(relative.begin(), relative.end());
              return validityChanges;
          };

    SECTION("Without noise the error is about the quantization step")
    {
        packing.unpack(y, u, v, unpacked);
        std::vector<double> relative;
        CHECK(errors(scene, unpacked, relative) == 0);
        CHECK(relative.back() < 3.0);
    }

    SECTION("The error with the noise of a codec stays small")
    {
        cv::RNG rng(4321);
        const auto addNoise = [&](const cv::Mat& plane, double sigma) {
            cv::Mat noise(plane.size(), CV_32FC1);
            rng.fill(noise, cv::RNG::NORMAL, 0.0, sigma);
            cv::Mat noisy;
            cv::Mat(plane).convertTo(noisy, CV_32FC1);
            noisy += noise;
            noisy.convertTo(noisy, CV_8UC1);
            return noisy;
        };
        for (const double sigma : {1.0, 2.0})
        {
            packing.unpack(addNoise(y, sigma), addNoise(u, sigma), addNoise(v, sigma), unpacked);
            std::vector<double> relative;
            CHECK(errors(scene, unpacked, relative) == 0);
            // The phase has an error of about one code and a half for each level of noise
            CHECK(relative[relative.size() * 95 / 100] < 2.0 + 2.5 * sigma);
            CHECK(relative.back() < 12.0 * sigma);
        }
    }

    SECTION("A depth edge only costs the precision of the coarse version")
    {
        cv::Mat edge(16, 33, CV_16UC1);
        for (int col = 0; col < edge.cols; ++col)
        {
            edge.col(col).setTo(col < 15 ? 1000 : 4000);
        }
        packing.pack(edge, y, u, v);
        packing.unpack(y, u, v, unpacked);
        for (int col = 0; col < edge.cols; ++col)
        {
            const int expected = edge.at<std::uint16_t>(0, col);
            const double error = std::abs(unpacked.at<std::uint16_t>(0, col) - expected);
            // Away from the edge the pixels are as precise as everywhere else
            CHECK(error <= (col < 13 || col > 17 ? 1.5 : 160.0) * step(expected));
        }
    }

    SECTION("Invalid planes are rejected")
    {
        CHECK_THROWS(packing.unpack(y, u.rowRange(0, 3), v, unpacked));
        CHECK_THROWS(packing.pack(cv::Mat(4, 4, CV_8UC1), y, u, v));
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
    auto depthTrack = server.publishDataTrack("c/depth/depth", "c");
    const auto sendRgb = [&](std::chrono::microseconds time, int sequence, std::uint8_t value) {
        const std::vector<std::uint8_t> rgba(4 * 4 * 4, value);
        rgbTrack->pushFrame(rgba.data(), 4, 4, {sequence, static_cast<std::uint64_t>(time.count())});
    };
    // The depth image is split in two chunks, and the ones in `lost` are not sent
    const auto sendDepth = [&](std::chrono::microseconds time,
                               int sequence,
                               std::uint16_t value,
                               const std::set<std::size_t>& lost = {}) {
        const cv::Mat depth(4, 4, CV_16UC1, cv::Scalar(value));
        auto chunks = encodeDepthChunks(dinrail::Stamp{time, sequence}, depth, 36);
        REQUIRE(chunks.size() == 2);
        for (std::size_t i = 0; i < chunks.size(); ++i)
        {
            if (lost.count(i) == 0)
            {
                depthTrack->push(std::move(chunks[i]), static_cast<std::uint64_t>(time.count()));
            }
        }
    };

    DinRailMultipleImagesNWCLiveKit client;
    client.setRoomFactory([&] { return std::make_unique<mock::MockRoom>(hub, "c"); });
    yarp::os::Property config;
    config.fromString("(fps 10) (images (rgb (width 4) (height 4)) (depth (width 4) (height 4))) "
                      "(server_identity robot) (room_name test_room) "
                      "(url ws://mock) (token t)");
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

    // Some chunks of a depth image are lost: the image is never used, not even after the next one
    // starts to arrive, and the client keeps the previous one
    sendRgb(600ms, 6, 60);
    sendDepth(600ms, 6, 6000, {1});
    sendRgb(700ms, 7, 70);
    sendDepth(700ms, 7, 7000, {0});
    sendRgb(800ms, 8, 80);
    sendDepth(800ms, 8, 8000);
    REQUIRE(client.getImages(data).ok());
    CHECK(data.allImagesValid());
    CHECK(data.stamp.time == 800ms);
    CHECK(depthValue() == 8000);

    sendRgb(900ms, 9, 90);
    sendDepth(900ms, 9, 9000, {1});
    sendRgb(1000ms, 10, 100);
    REQUIRE(client.getImages(data).ok());
    CHECK(data.stamp.time == 1000ms);
    CHECK(data.images.at("depth").status.state() == dinrail::ImageState::NOT_SYNCHRONIZED);
    CHECK(data.images.at("depth").stamp.time == 800ms);
    CHECK(depthValue() == 8000);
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
    // Nothing is sampled without clients, so there is no rate to report
    CHECK_FALSE(description.images[0].updateRate.has_value());

    setup.server().detach();
    CHECK_FALSE(setup.server().describeSource().attached);
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::UpdateRate", "[yarp::dev]")
{
    Setup setup;
    auto client = setup.openClient("client_a", "(fps 10) (images (rgb (width 32) (height 24)))");
    REQUIRE(client);
    const auto rate = [&] { return setup.server().describeSource().images[0].updateRate; };

    CHECK_FALSE(rate().has_value());

    // The camera produces 10 images per second
    for (int i = 0; i < 20; ++i)
    {
        setup.step(100ms);
    }
    REQUIRE(rate().has_value());
    CHECK(*rate() == Catch::Approx(10.0).margin(0.6));

    // The device is still asked for the images at the same rate, but they do not change
    for (int i = 0; i < 30; ++i)
    {
        setup.idle(100ms);
    }
    REQUIRE(rate().has_value());
    CHECK(*rate() == 0.0);

    for (int i = 0; i < 20; ++i)
    {
        setup.step(100ms);
    }
    REQUIRE(rate().has_value());
    CHECK(*rate() == Catch::Approx(10.0).margin(0.6));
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

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::Groups", "[yarp::dev]")
{
    Setup setup("", true);
    dinrail::MultipleImagesData data;
    const auto blue = [](const dinrail::ImageSample& sample, int row, int col) {
        return static_cast<int>(sample.image.at<cv::Vec3b>(row, col)[0]);
    };

    SECTION("Images with the same width are stacked in a single track")
    {
        auto client = setup.openClient("client_a",
                                       "(fps 10) (images (rgb (width 32) (height 24) (group "
                                       "pair)) (rgb2 (width 32) (height 24) (group pair)) "
                                       "(depth))");
        REQUIRE(client);
        // One track for the two images, and the mock checks the size of its frames
        CHECK(setup.hub.trackNames()
              == std::vector<std::string>{"client_a/depth/depth", "client_a/group/pair"});

        setup.step(0ms);
        REQUIRE(client->getImages(data).ok());
        CHECK(data.allImagesValid());
        REQUIRE(data.images.size() == 3);
        // The video is converted to and from I420, so the colors are not exact
        const int expectedRgb = (10 + setup.sequence()) % 200;
        const int expectedRgb2 = (100 + setup.sequence()) % 200;
        for (int row : {1, 22})
        {
            CHECK(data.images.at("rgb").image.size() == cv::Size(32, 24));
            CHECK(data.images.at("rgb2").image.size() == cv::Size(32, 24));
            CHECK(std::abs(blue(data.images.at("rgb"), row, 5) - expectedRgb) <= 3);
            CHECK(std::abs(blue(data.images.at("rgb2"), row, 5) - expectedRgb2) <= 3);
        }
        CHECK(data.images.at("rgb").stamp.time == setup.cameraTime());
        CHECK(data.images.at("rgb2").stamp.sequenceNumber == setup.sequence());

        // The calibration is the one of each image, not of the track
        dinrail::CameraIntrinsics intrinsics;
        REQUIRE(client->getImageIntrinsics("rgb2", intrinsics).ok());
        CHECK(intrinsics.cameraMatrix(0, 0) == Catch::Approx(25.0));
        CHECK(intrinsics.cameraMatrix(1, 2) == Catch::Approx((24 + 0.5) * 0.5 - 0.5));
        std::unordered_map<std::string, std::string> frameNames;
        REQUIRE(client->getImagesFrameNames(frameNames).ok());
        CHECK(frameNames.size() == 3);
        CHECK(frameNames.at("rgb2") == "rgb2_optical");
        dinrail::ImagesExtrinsics extrinsics;
        REQUIRE(client->getImagesExtrinsics("base", extrinsics).ok());
        CHECK(extrinsics.transforms.at("rgb2")(0, 3) == -0.1);

        // The images are sent when the group is due
        setup.step(150ms);
        REQUIRE(client->getImages(data).ok());
        CHECK(data.allImagesValid());
        CHECK(data.images.at("rgb").stamp.time == data.images.at("rgb2").stamp.time);
        CHECK(data.stamp.time == setup.cameraTime());
    }

    SECTION("Images with the same height are placed side by side")
    {
        auto client = setup.openClient("client_a",
                                       "(fps 10) (images (rgb (width 32) (height 24) (group "
                                       "pair)) (rgb2 (width 16) (height 24) (group pair)))");
        REQUIRE(client);
        setup.step(0ms);
        REQUIRE(client->getImages(data).ok());
        CHECK(data.allImagesValid());
        CHECK(data.images.at("rgb").image.size() == cv::Size(32, 24));
        CHECK(data.images.at("rgb2").image.size() == cv::Size(16, 24));
        CHECK(std::abs(blue(data.images.at("rgb"), 12, 31) - (10 + setup.sequence()) % 200) <= 3);
        CHECK(std::abs(blue(data.images.at("rgb2"), 12, 0) - (100 + setup.sequence()) % 200) <= 3);
    }

    SECTION("Lossless depth images are sent in a single message")
    {
        auto client = setup.openClient("client_a",
                                       "(fps 10) (images (depth (group d)) (depth2 (group d)))");
        REQUIRE(client);
        CHECK(setup.hub.trackNames() == std::vector<std::string>{"client_a/group/d/depth"});
        setup.step(0ms);
        REQUIRE(client->getImages(data).ok());
        CHECK(data.allImagesValid());
        CHECK(sameImage(data.images.at("depth").image, setup.camera().depthImage()));
        CHECK(sameImage(data.images.at("depth2").image, setup.camera().depth2Image()));

        // The images of a group are sent or skipped together, also if they are not synchronized
        setup.step(200ms, dinrail::ImageState::MISSING);
        REQUIRE(client->getImages(data).ok());
        CHECK(data.images.at("depth").stamp.time == data.images.at("depth2").stamp.time);
        CHECK(data.images.at("depth").stamp.time < setup.cameraTime());
        setup.step(200ms, dinrail::ImageState::NOT_SYNCHRONIZED);
        REQUIRE(client->getImages(data).ok());
        CHECK(data.images.at("depth").stamp.time < setup.cameraTime());
        CHECK(data.images.at("depth2").stamp.time < setup.cameraTime());

        // An image that is not in a group is sent also if it is not synchronized
        auto single = setup.openClient("client_b", "(fps 10) (images (depth))");
        REQUIRE(single);
        setup.step(200ms, dinrail::ImageState::NOT_SYNCHRONIZED);
        REQUIRE(single->getImages(data).ok());
        CHECK(data.images.at("depth").stamp.time == setup.cameraTime());
    }

    SECTION("Lossy depth images share a video")
    {
        auto client = setup.openClient("client_a",
                                       "(fps 10) (images (depth (encoding lossy) (group d)) "
                                       "(depth2 "
                                       "(encoding lossy) (group d)))");
        REQUIRE(client);
        CHECK(setup.hub.trackNames() == std::vector<std::string>{"client_a/group/d"});
        setup.step(0ms);
        REQUIRE(client->getImages(data).ok());
        CHECK(data.allImagesValid());
        for (const auto& [name, expected] :
             {std::pair<const char*, cv::Mat>{"depth", setup.camera().depthImage()},
              std::pair<const char*, cv::Mat>{"depth2", setup.camera().depth2Image()}})
        {
            const cv::Mat& received = data.images.at(name).image;
            REQUIRE(received.size() == expected.size());
            CHECK(cv::countNonZero((received == 0) != (expected == 0)) == 0);
            double worst = 0.0;
            cv::minMaxLoc(cv::abs(cv::Mat1d(received) - cv::Mat1d(expected)), nullptr, &worst);
            CHECK(worst < 120.0);
        }
    }

    SECTION("The images of a group need to be compatible")
    {
        // Different formats
        CHECK_FALSE(setup.openClient("c", "(fps 10) (images (rgb (group g)) (depth (group g)))"));
        // No common dimension: 32x24 and 16x16
        CHECK_FALSE(setup.openClient("c",
                                     "(fps 10) (images (rgb (width 32) (height 24) (group g)) "
                                     "(rgb2 (width 16) (height 16) (group g)))"));
        // Different codecs, different encodings
        CHECK_FALSE(setup.openClient("c",
                                     "(fps 10) (images (rgb (codec vp8) (group g)) (rgb2 (codec "
                                     "vp9) (group g)))"));
        CHECK_FALSE(setup.openClient("c",
                                     "(fps 10) (images (depth (encoding lossy) (group g)) "
                                     "(depth2 (group g)))"));
        // An empty name is not a group
        CHECK_FALSE(setup.openClient("c", "(fps 10) (images (rgb (group \"\")))"));
        CHECK(setup.hub.trackNames().empty());
        CHECK(setup.openClient("c", "(fps 10) (images (rgb (group g)) (rgb2 (group g)))"));
    }
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::LossyDepth", "[yarp::dev]")
{
    Setup setup;
    auto lossy = setup.openClient("client_a",
                                  "(fps 10) (images (depth (encoding lossy)) (rgb (width 32) "
                                  "(height 24)))");
    REQUIRE(lossy);
    auto lossless = setup.openClient("client_b", "(fps 10) (images (depth))");
    REQUIRE(lossless);

    // The depth is a video: no data track, and its bitrate depends on the size of the image
    const auto tracks = setup.hub.trackNames();
    CHECK(std::find(tracks.begin(), tracks.end(), "client_a/depth") != tracks.end());
    CHECK(std::find(tracks.begin(), tracks.end(), "client_a/depth/depth") == tracks.end());
    CHECK(setup.hub.bitrateOf("robot/client_a/depth") == 1000);
    CHECK(setup.hub.bitrateOf("robot/client_a/rgb") == 0);

    setup.step(0ms);
    dinrail::MultipleImagesData data;
    REQUIRE(lossy->getImages(data).ok());
    CHECK(data.allImagesValid());
    CHECK(data.stamp.time == setup.cameraTime());
    const dinrail::ImageSample& depth = data.images.at("depth");
    CHECK(depth.stamp.time == setup.cameraTime());
    CHECK(depth.stamp.sequenceNumber == setup.sequence());
    REQUIRE(dinrail::hasImageFormat(depth.image, dinrail::ImageFormat::DEPTH16));

    // The pixels without measurement are kept, the others are approximated
    const cv::Mat expected = setup.camera().depthImage();
    REQUIRE(depth.image.size() == expected.size());
    double worst = 0.0;
    for (int row = 0; row < expected.rows; ++row)
    {
        for (int col = 0; col < expected.cols; ++col)
        {
            const int wanted = expected.at<std::uint16_t>(row, col);
            const int received = depth.image.at<std::uint16_t>(row, col);
            CHECK((wanted == 0) == (received == 0));
            if (wanted != 0)
            {
                worst = std::max(worst, static_cast<double>(std::abs(received - wanted)));
            }
        }
    }
    // The rows of the camera are 100 mm apart, which is a steep slope for the chroma planes
    CHECK(worst < 120.0);

    // The same image is lossless for the other client
    REQUIRE(lossless->getImages(data).ok());
    CHECK(sameImage(data.images.at("depth").image, expected));

    SECTION("The parameters are used")
    {
        auto precise = setup.openClient("client_c",
                                        "(fps 10) (images (depth (encoding lossy) (range_m 3) "
                                        "(step_mm 1)))");
        REQUIRE(precise);
        setup.step(100ms);
        REQUIRE(precise->getImages(data).ok());
        CHECK(data.allImagesValid());
    }

    SECTION("A bitrate can be set")
    {
        Setup other("(depth_video_bitrate 4000)");
        auto client = other.openClient("c", "(fps 10) (images (depth (encoding lossy)))");
        REQUIRE(client);
        CHECK(other.hub.bitrateOf("robot/c/depth") == 4000);
    }

    SECTION("Invalid requests")
    {
        // Not a depth image, odd size, invalid parameters
        CHECK_FALSE(setup.openClient("c", "(fps 10) (images (rgb (encoding lossy)))"));
        CHECK_FALSE(setup.openClient("c", "(fps 10) (images (depth (encoding other)))"));
        CHECK_FALSE(setup.openClient("c", "(fps 10) (images (depth (range_m 3)))"));
        CHECK_FALSE(setup.openClient("c",
                                     "(fps 10) (images (depth (encoding lossy) (width 31) "
                                     "(height 23)))"));
        CHECK_FALSE(
            setup.openClient("c", "(fps 10) (images (depth (encoding lossy) (step_mm -1)))"));
        CHECK_FALSE(
            setup.openClient("c", "(fps 10) (images (depth (encoding lossy) (step_mm 1000)))"));
        CHECK_FALSE(setup.openClient("c", "(packing_threads -1) (fps 10) (images (depth))"));
        // The parameters of the lossy depth need the lossy encoding
        CHECK_FALSE(
            setup.openClient("c", "(fps 10) (images (depth (encoding lossless) (step_mm 1)))"));
    }
}

TEST_CASE("dev::DinRailMultipleImagesLiveKitTest::Codecs", "[yarp::dev]")
{
    using dinrail::livekit_transport::VideoCodec;
    using namespace dinrail::multipleimages_livekit;

    SECTION("The codec of the server is the default one of the images")
    {
        Setup setup("(video_codec VP9)");
        auto client = setup.openClient("c",
                                       "(fps 10) (images (rgb (width 32) (height 24)) (depth "
                                       "(encoding lossy)))");
        REQUIRE(client);
        CHECK(setup.hub.codecOf("robot/c/rgb") == VideoCodec::VP9);
        CHECK(setup.hub.codecOf("robot/c/depth") == VideoCodec::VP9);
    }

    SECTION("Each image can have its own codec")
    {
        Setup setup;
        auto client = setup.openClient("c",
                                       "(fps 10) (images (rgb (codec av1)) (depth (encoding lossy) "
                                       "(codec H264)))");
        REQUIRE(client);
        CHECK(setup.hub.codecOf("robot/c/rgb") == VideoCodec::AV1);
        CHECK(setup.hub.codecOf("robot/c/depth") == VideoCodec::H264);

        auto other = setup.openClient("d", "(fps 10) (images (rgb))");
        REQUIRE(other);
        CHECK(setup.hub.codecOf("robot/d/rgb") == VideoCodec::Default);
        setup.step(0ms);
        dinrail::MultipleImagesData data;
        REQUIRE(client->getImages(data).ok());
        CHECK(data.allImagesValid());
    }

    SECTION("Invalid codecs")
    {
        Setup setup;
        CHECK_FALSE(setup.openClient("c", "(fps 10) (images (rgb (codec vp7)))"));
        // The parameters of the depth are rejected for the other images, whatever the value
        CHECK_FALSE(setup.openClient("c", "(fps 10) (images (rgb (encoding lossless)))"));
        CHECK_FALSE(setup.openClient("c", "(fps 10) (images (rgb (encoding lossy)))"));
        // The lossless depth does not use a video
        CHECK_FALSE(setup.openClient("c", "(fps 10) (images (depth (codec vp8)))"));
        CHECK(setup.hub.trackNames().empty());
        CHECK(setup.openClient("c",
                               "(fps 10) (images (rgb (codec vp8)) (depth (encoding lossless)))"));
    }

    SECTION("The codec travels in the protocol")
    {
        ConfigureRequest request;
        request.images = {{"rgb", 0, 0}};
        request.images[0].codec = "h265";
        ConfigureRequest decodedRequest;
        REQUIRE(decode(encode(request), decodedRequest));
        CHECK(decodedRequest.images[0].codec == "h265");

        ConfigureReply reply;
        reply.fps = 10.0;
        reply.images = {{"rgb", dinrail::ImageFormat::BGR8, 4, 4, "c/rgb"}};
        reply.images[0].codec = "vp9";
        ConfigureReply decodedReply;
        REQUIRE(decode(encode(reply), decodedReply));
        CHECK(decodedReply.images[0].codec == "vp9");
    }

    CHECK(dinrail::livekit_transport::videoCodecFromString("AV1") == VideoCodec::AV1);
    CHECK_FALSE(dinrail::livekit_transport::videoCodecFromString("vp7"));
    CHECK(dinrail::livekit_transport::videoCodecToString(VideoCodec::Default).empty());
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
