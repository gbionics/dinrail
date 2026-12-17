// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "DinRailMultipleImagesWebViewer.h"

#include "LiveKitToken.h"
#include "MockLiveKit.h"
#include "MultipleImagesLiveKitProtocol.h"
#include "SimulatedCamera.h"

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <openssl/hmac.h>

#include <yarp/os/Network.h>
#include <yarp/os/Property.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <opencv2/core.hpp>

#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

using namespace std::chrono_literals;
using nlohmann::json;
namespace livekit_token = dinrail::livekit_token;

namespace
{

constexpr int kWidth = 64;
constexpr int kHeight = 48;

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

std::string base64UrlDecode(const std::string& text)
{
    static const std::string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz012345"
                                        "6789-_";
    std::string out;
    std::uint32_t buffer = 0;
    int bits = 0;
    for (const char c : text)
    {
        const auto value = alphabet.find(c);
        REQUIRE(value != std::string::npos);
        buffer = (buffer << 6) | static_cast<std::uint32_t>(value);
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            out += static_cast<char>((buffer >> bits) & 0xFF);
        }
    }
    return out;
}

struct DecodedToken
{
    json header;
    json payload;
    bool signatureIsValid{false};
};

DecodedToken decodeToken(const std::string& token, const std::string& secret)
{
    const auto firstDot = token.find('.');
    const auto secondDot = token.find('.', firstDot + 1);
    REQUIRE(firstDot != std::string::npos);
    REQUIRE(secondDot != std::string::npos);

    DecodedToken decoded;
    decoded.header = json::parse(base64UrlDecode(token.substr(0, firstDot)));
    decoded.payload
        = json::parse(base64UrlDecode(token.substr(firstDot + 1, secondDot - firstDot - 1)));

    const std::string signingInput = token.substr(0, secondDot);
    unsigned char expected[EVP_MAX_MD_SIZE];
    unsigned int expectedSize = 0;
    HMAC(EVP_sha256(),
         secret.data(),
         static_cast<int>(secret.size()),
         reinterpret_cast<const unsigned char*>(signingInput.data()),
         signingInput.size(),
         expected,
         &expectedSize);
    decoded.signatureIsValid
        = base64UrlDecode(token.substr(secondDot + 1))
          == std::string(reinterpret_cast<const char*>(expected), expectedSize);
    return decoded;
}

// A viewer attached to a simulated camera, with its streaming part in a mock of LiveKit
class Setup
{
public:
    explicit Setup(const std::string& parameters = "", bool attach = true)
    {
        m_viewer.streamer().setRoomFactory(
            [this] { return std::make_unique<mock::MockRoom>(hub, "robot"); });
        REQUIRE(open(parameters));
        if (attach)
        {
            REQUIRE(m_viewer.attach(&m_camera.driver()));
        }
    }

    bool open(const std::string& parameters)
    {
        yarp::os::Property config;
        config.fromString(parameters);
        if (!config.check("port"))
        {
            config.put("port", 0);
        }
        if (!config.check("room_name"))
        {
            config.put("room_name", "test_room");
        }
        if (!config.check("api_key"))
        {
            config.put("api_key", "test_key");
            config.put("api_secret", "test_secret");
        }
        return m_viewer.open(config);
    }

    httplib::Client client() const
    {
        httplib::Client client("127.0.0.1", m_viewer.port());
        client.set_connection_timeout(2);
        client.set_read_timeout(5);
        return client;
    }

    DinRailMultipleImagesWebViewer& viewer()
    {
        return m_viewer;
    }

    mock::SimulatedCamera& camera()
    {
        return m_camera;
    }

    mock::MockHub hub;

private:
    yarp::os::Network m_network;
    mock::SimulatedCamera m_camera{kWidth, kHeight};
    DinRailMultipleImagesWebViewer m_viewer;
};

} // namespace

TEST_CASE("dev::DinRailMultipleImagesWebViewerTest::Token", "[yarp::dev]")
{
    const std::string token = livekit_token::createToken("key",
                                                         "secret",
                                                         "someone",
                                                         "room",
                                                         {.canSubscribe = true,
                                                          .canPublish = false,
                                                          .canPublishData = true},
                                                         std::chrono::minutes(10));
    const DecodedToken decoded = decodeToken(token, "secret");
    CHECK(decoded.signatureIsValid);
    CHECK(decodeToken(token, "another secret").signatureIsValid == false);
    CHECK(decoded.header == json{{"alg", "HS256"}, {"typ", "JWT"}});
    CHECK(decoded.payload.at("iss") == "key");
    CHECK(decoded.payload.at("sub") == "someone");
    CHECK(decoded.payload.at("exp").get<int>() - decoded.payload.at("nbf").get<int>() == 600);
    const json& grant = decoded.payload.at("video");
    CHECK(grant.at("room") == "room");
    CHECK(grant.at("roomJoin") == true);
    CHECK(grant.at("canSubscribe") == true);
    CHECK(grant.at("canPublish") == false);
    CHECK(grant.at("canPublishData") == true);
    // The secret must never be part of the token
    CHECK(token.find("secret") == std::string::npos);

    // Without the credentials, the identity or the room, there is no valid token
    CHECK(livekit_token::createToken("", "secret", "id", "room", {}, 1s).empty());
    CHECK(livekit_token::createToken("key", "", "id", "room", {}, 1s).empty());
    CHECK(livekit_token::createToken("key", "secret", "", "room", {}, 1s).empty());
    CHECK(livekit_token::createToken("key", "secret", "id", "", {}, 1s).empty());

    const std::string first = livekit_token::createRandomIdentity("viewer-");
    CHECK(first.rfind("viewer-", 0) == 0);
    CHECK(first.size() == 7 + 16);
    CHECK(first != livekit_token::createRandomIdentity("viewer-"));
}

TEST_CASE("dev::DinRailMultipleImagesWebViewerTest::WebApplication", "[yarp::dev]")
{
    Setup setup;
    httplib::Client client = setup.client();

    SECTION("The web application is served")
    {
        const auto page = client.Get("/");
        REQUIRE(page);
        CHECK(page->status == 200);
        CHECK(page->get_header_value("Content-Type").find("text/html") == 0);
        CHECK(page->body.find("Robot cameras") != std::string::npos);

        const auto index = client.Get("/index.html");
        REQUIRE(index);
        CHECK(index->body == page->body);

        const auto script = client.Get("/app.js");
        REQUIRE(script);
        CHECK(script->status == 200);
        CHECK(script->get_header_value("Content-Type").find("text/javascript") == 0);
        CHECK(script->body.find("dinrail.multipleimages.configure") != std::string::npos);

        const auto style = client.Get("/style.css");
        REQUIRE(style);
        CHECK(style->get_header_value("Content-Type").find("text/css") == 0);

        // The LiveKit client is embedded, so the browser does not need internet access
        const auto library = client.Get("/livekit-client.umd.js");
        REQUIRE(library);
        CHECK(library->status == 200);
        CHECK(library->body.size() > 100000);
        CHECK(library->body.find("performRpc") != std::string::npos);

        const auto missing = client.Get("/secret.txt");
        REQUIRE(missing);
        CHECK(missing->status == 404);
    }

    SECTION("Health")
    {
        const auto health = client.Get("/api/health");
        REQUIRE(health);
        CHECK(json::parse(health->body) == json{{"status", "ok"}});
    }

    SECTION("Description of the images")
    {
        setup.camera().acquire(2s, 5, dinrail::ImageState::MISSING);
        const auto response = client.Get("/api/images");
        REQUIRE(response);
        CHECK(response->get_header_value("Cache-Control") == "no-store");
        const json body = json::parse(response->body);
        CHECK(body.at("attached") == true);
        CHECK(body.at("max_fps").get<double>() == Catch::Approx(30.0));
        CHECK(body.at("default_fps") == 10);
        CHECK(body.at("default_width") == 640);
        CHECK(body.at("stamp_ns") == 2'000'000'000);
        REQUIRE(body.at("images").size() == 2);
        const json& rgb = body.at("images").at(0);
        CHECK(rgb.at("name") == "rgb");
        CHECK(rgb.at("format") == "bgr8");
        CHECK(rgb.at("width") == kWidth);
        CHECK(rgb.at("height") == kHeight);
        CHECK(rgb.at("state") == "valid");
        CHECK(rgb.at("stamp_ns") == 2'000'000'000);
        CHECK(rgb.at("update_rate").is_null());
        const json& depth = body.at("images").at(1);
        CHECK(depth.at("name") == "depth");
        CHECK(depth.at("state") == "missing");

        setup.viewer().detach();
        const json detached = json::parse(client.Get("/api/images")->body);
        CHECK(detached.at("attached") == false);
        CHECK(detached.at("images").empty());
    }
}

TEST_CASE("dev::DinRailMultipleImagesWebViewerTest::Controls", "[yarp::dev]")
{
    Setup setup("(fps 20) (fps_options (2.5 12.5)) (default_fps 7.5) (width_options (0 480))");
    const auto response = setup.client().Get("/api/images");
    REQUIRE(response);
    REQUIRE(response->status == 200);
    const json body = json::parse(response->body);
    CHECK(body.at("max_fps") == 20);
    CHECK(body.at("fps_options") == json::array({2.5, 12.5, 7.5}));
    CHECK(body.at("default_fps") == 7.5);
    CHECK(body.at("width_options") == json::array({0, 480}));
    CHECK(body.at("default_width") == 0);
}

TEST_CASE("dev::DinRailMultipleImagesWebViewerTest::Session", "[yarp::dev]")
{
    Setup setup("(url ws://127.0.0.1:7880) (token_validity 120) (depth_min 300) (depth_max 3000) "
                "(server_identity gateway)");
    httplib::Client client = setup.client();

    const auto response = client.Post("/api/session");
    REQUIRE(response);
    REQUIRE(response->status == 200);
    CHECK(response->get_header_value("Cache-Control") == "no-store");
    const json session = json::parse(response->body);

    CHECK(session.at("server_identity") == "gateway");
    CHECK(session.at("room_name") == "test_room");
    CHECK(session.at("depth_min") == 300.0);
    CHECK(session.at("depth_max") == 3000.0);
    // The LiveKit server is on the same machine of the device, so the browser uses the address
    // that it used to reach the device
    CHECK(session.at("server_url") == "ws://127.0.0.1:7880");

    // The token is receive-only, it cannot be used to publish video, and it is valid for a short
    // time
    const DecodedToken token = decodeToken(session.at("participant_token"), "test_secret");
    CHECK(token.signatureIsValid);
    CHECK(token.payload.at("iss") == "test_key");
    CHECK(token.payload.at("sub") == session.at("identity"));
    CHECK(token.payload.at("exp").get<int>() - token.payload.at("nbf").get<int>() == 120);
    CHECK(token.payload.at("video").at("room") == "test_room");
    CHECK(token.payload.at("video").at("canSubscribe") == true);
    CHECK(token.payload.at("video").at("canPublish") == false);
    CHECK(session.dump().find("test_secret") == std::string::npos);

    SECTION("Each browser has its own identity")
    {
        const json other = json::parse(client.Post("/api/session")->body);
        CHECK(other.at("identity") != session.at("identity"));
    }

    SECTION("The server is reached at the address used by the browser")
    {
        const json remote = json::parse(
            client.Post("/api/session", httplib::Headers{{"Host", "robot.local:8080"}}, "", "")
                ->body);
        CHECK(remote.at("server_url") == "ws://robot.local:7880");

        const json ipv6 = json::parse(
            client.Post("/api/session", httplib::Headers{{"Host", "[fe80::1]:8080"}}, "", "")->body);
        CHECK(ipv6.at("server_url") == "ws://[fe80::1]:7880");
    }
}

TEST_CASE("dev::DinRailMultipleImagesWebViewerTest::PublicUrl", "[yarp::dev]")
{
    SECTION("An explicit public url is always used")
    {
        Setup setup("(public_url wss://livekit.example.com)");
        const json session = json::parse(setup.client().Post("/api/session")->body);
        CHECK(session.at("server_url") == "wss://livekit.example.com");
    }

    SECTION("The url of a remote LiveKit server is used as it is")
    {
        Setup setup("(url wss://project.livekit.cloud) (api_key key) (api_secret secret)");
        const json session = json::parse(setup.client().Post("/api/session")->body);
        CHECK(session.at("server_url") == "wss://project.livekit.cloud");
    }
}

TEST_CASE("dev::DinRailMultipleImagesWebViewerTest::Streaming", "[yarp::dev]")
{
    using namespace dinrail::multipleimages_livekit;

    Setup setup;
    httplib::Client client = setup.client();

    // A browser, that uses the session of the viewer and the RPC of the server, as the web page
    // does
    const json session = json::parse(client.Post("/api/session")->body);
    const std::string identity = session.at("identity");
    mock::MockRoom browser(setup.hub, identity);
    REQUIRE(browser.connect("", "", {}));

    std::mutex framesMutex;
    cv::Mat colors;
    int frames = 0;
    browser.subscribeVideo(session.at("server_identity"),
                           identity + "/depth",
                           [&](const std::uint8_t* rgba, int width, int height, const auto&) {
                               std::lock_guard<std::mutex> lock(framesMutex);
                               cv::Mat(height, width, CV_8UC4, const_cast<std::uint8_t*>(rgba))
                                   .copyTo(colors);
                               ++frames;
                           });

    ConfigureRequest request;
    request.fps = 10.0;
    request.images = {{"depth", 32, 24}};
    request.images[0].render = kRenderColormap;
    request.images[0].rangeMin = session.at("depth_min");
    request.images[0].rangeMax = session.at("depth_max");
    std::string response;
    REQUIRE(browser.performRpc(session.at("server_identity"),
                               kConfigureMethod,
                               encode(request),
                               2s,
                               response));
    ConfigureReply reply;
    REQUIRE(decode(response, reply));
    REQUIRE(reply.status == dinrail::StatusCode::Ok);
    CHECK(reply.images.at(0).track == identity + "/depth");

    // The images are streamed by the thread of the viewer
    REQUIRE(waitFor([&] {
        std::lock_guard<std::mutex> lock(framesMutex);
        return frames > 0;
    }));
    {
        std::lock_guard<std::mutex> lock(framesMutex);
        CHECK(colors.size() == cv::Size(32, 24));
    }

    // When the browser leaves the room, the tracks are removed
    browser.disconnect();
    REQUIRE(waitFor([&] { return setup.hub.trackNames().empty(); }));
}

TEST_CASE("dev::DinRailMultipleImagesWebViewerTest::Lifecycle", "[yarp::dev]")
{
    SECTION("The server stops when the device is closed, and it can be opened again")
    {
        Setup setup;
        const int port = setup.viewer().port();
        REQUIRE(port > 0);
        REQUIRE(setup.client().Get("/api/health"));

        REQUIRE(setup.viewer().close());
        CHECK(setup.viewer().port() == 0);
        httplib::Client closed("127.0.0.1", port);
        closed.set_connection_timeout(1);
        CHECK_FALSE(closed.Get("/api/health"));

        REQUIRE(setup.open(""));
        CHECK(setup.client().Get("/api/health"));
    }

    SECTION("The page can be opened before a camera is attached")
    {
        Setup setup("", false);
        const json body = json::parse(setup.client().Get("/api/images")->body);
        CHECK(body.at("attached") == false);
        CHECK(setup.client().Get("/")->status == 200);
        REQUIRE(setup.viewer().attach(&setup.camera().driver()));
        CHECK(json::parse(setup.client().Get("/api/images")->body).at("attached") == true);
    }

    SECTION("A port that is in use is reported")
    {
        Setup setup;
        DinRailMultipleImagesWebViewer second;
        second.streamer().setRoomFactory(
            [&] { return std::make_unique<mock::MockRoom>(setup.hub, "robot2"); });
        yarp::os::Property config;
        config.put("port", setup.viewer().port());
        config.put("room_name", "test_room");
        CHECK_FALSE(second.open(config));
        CHECK(second.port() == 0);
    }
}

TEST_CASE("dev::DinRailMultipleImagesWebViewerTest::Parameters", "[yarp::dev]")
{
    yarp::os::Network network;
    mock::MockHub hub;
    DinRailMultipleImagesWebViewer viewer;
    viewer.streamer().setRoomFactory(
        [&] { return std::make_unique<mock::MockRoom>(hub, "robot"); });
    const auto opens = [&](const std::string& parameters) {
        yarp::os::Property config;
        config.fromString(parameters);
        if (!config.check("port"))
        {
            config.put("port", 0);
        }
        config.put("room_name", "test_room");
        const bool opened = viewer.open(config);
        viewer.close();
        return opened;
    };

    // The defaults of livekit-server --dev can only be used for a server on the same machine
    CHECK(opens(""));
    CHECK_FALSE(opens("(url ws://livekit.example.com:7880)"));
    CHECK(opens("(url ws://livekit.example.com:7880) (api_key key) (api_secret secret)"));
    CHECK_FALSE(opens("(url ws://livekit.example.com:7880) (api_key key)"));
    CHECK_FALSE(opens("(url not-a-url)"));
    CHECK_FALSE(opens("(port 70000)"));
    CHECK_FALSE(opens("(port -1)"));
    CHECK_FALSE(opens("(token_validity 0)"));
    CHECK_FALSE(opens("(depth_min 500) (depth_max 100)"));
    CHECK_FALSE(opens("(depth_min -1)"));
    CHECK_FALSE(opens("(bind_address \"\")"));
    CHECK_FALSE(opens("(fps 0)"));
    CHECK_FALSE(opens("(fps_options ())"));
    CHECK_FALSE(opens("(fps_options (5 5))"));
    CHECK_FALSE(opens("(default_fps 0)"));
    CHECK_FALSE(opens("(width_options (320 480.5))"));
    CHECK_FALSE(opens("(default_width native)"));
}
