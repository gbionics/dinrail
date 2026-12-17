// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "DinRailMultipleImagesWebViewer.h"

#include "LiveKitToken.h"
#include "WebAssets.h"

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <yarp/os/Bottle.h>
#include <yarp/os/LogComponent.h>
#include <yarp/os/LogStream.h>
#include <yarp/os/Property.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <optional>
#include <regex>
#include <string>
#include <thread>
#include <vector>

namespace
{
YARP_LOG_COMPONENT(MULTIPLEIMAGES_WEB, "dinrail.devices.dr_multipleimages_web_viewer")

using nlohmann::json;

struct ControlOptions
{
    std::vector<double> values;
    double selected;
};

std::optional<ControlOptions> readControlOptions(const yarp::os::Searchable& config,
                                                 const char* optionsKey,
                                                 const char* defaultKey,
                                                 ControlOptions options,
                                                 bool width)
{
    const auto readValue = [width](const yarp::os::Value& value) -> std::optional<double> {
        if (!(value.isInt32() || value.isInt64() || value.isFloat64()))
        {
            return std::nullopt;
        }
        const double number = value.asFloat64();
        if (!std::isfinite(number)
            || (width ? number < 0 || std::trunc(number) != number
                            || number > std::numeric_limits<int>::max()
                      : number <= 0))
        {
            return std::nullopt;
        }
        return number;
    };
    const auto contains = [&options](double value) {
        return std::find(options.values.begin(), options.values.end(), value)
               != options.values.end();
    };

    if (config.check(optionsKey))
    {
        const auto* list = config.find(optionsKey).asList();
        if (list == nullptr || list->size() == 0)
        {
            yCError(MULTIPLEIMAGES_WEB) << optionsKey << "must be a non-empty list";
            return std::nullopt;
        }
        options.values.clear();
        for (size_t i = 0; i < list->size(); ++i)
        {
            const auto value = readValue(list->get(i));
            if (!value || contains(*value))
            {
                yCError(MULTIPLEIMAGES_WEB) << "Invalid or duplicate value in" << optionsKey << ":"
                                            << list->get(i).toString();
                return std::nullopt;
            }
            options.values.push_back(*value);
        }
    }
    if (config.check(defaultKey))
    {
        const auto value = readValue(config.find(defaultKey));
        if (!value)
        {
            yCError(MULTIPLEIMAGES_WEB)
                << "Invalid" << defaultKey << ":" << config.find(defaultKey).toString();
            return std::nullopt;
        }
        options.selected = *value;
        if (!contains(*value))
        {
            options.values.push_back(*value);
        }
    } else if (!contains(options.selected))
    {
        options.selected = options.values.front();
    }
    return options;
}

std::string readString(yarp::os::Searchable& config,
                       const char* parameter,
                       const char* environmentVariable,
                       const std::string& fallback)
{
    if (config.check(parameter))
    {
        return config.find(parameter).asString();
    }
    if (environmentVariable != nullptr)
    {
        if (const char* value = std::getenv(environmentVariable); value != nullptr && *value != 0)
        {
            return value;
        }
    }
    return fallback;
}

struct ParsedUrl
{
    std::string scheme;
    std::string host;
    std::string port;
    std::string path;
};

std::optional<ParsedUrl> parseUrl(const std::string& url)
{
    static const std::regex pattern(
        R"(^([a-zA-Z][a-zA-Z0-9+.-]*)://(\[[^\]]+\]|[^/:]+)(?::(\d+))?(/.*)?$)");
    std::smatch match;
    if (!std::regex_match(url, match, pattern))
    {
        return std::nullopt;
    }
    return ParsedUrl{match[1], match[2], match[3], match[4]};
}

bool isLoopback(const std::string& host)
{
    return dinrail::livekit_token::isLocalHost(host);
}

// Host of a "Host" header of HTTP, without the port
std::string hostWithoutPort(const std::string& hostHeader)
{
    if (!hostHeader.empty() && hostHeader.front() == '[')
    {
        const auto end = hostHeader.find(']');
        return end == std::string::npos ? hostHeader : hostHeader.substr(0, end + 1);
    }
    return hostHeader.substr(0, hostHeader.find(':'));
}

const char* formatName(dinrail::ImageFormat format)
{
    switch (format)
    {
    case dinrail::ImageFormat::BGR8:
        return "bgr8";
    case dinrail::ImageFormat::BGRA8:
        return "bgra8";
    case dinrail::ImageFormat::DEPTH16:
        return "depth16";
    }
    return "";
}

const char* stateName(dinrail::ImageState state)
{
    switch (state)
    {
    case dinrail::ImageState::VALID:
        return "valid";
    case dinrail::ImageState::NOT_SYNCHRONIZED:
        return "not_synchronized";
    case dinrail::ImageState::MISSING:
        return "missing";
    }
    return "";
}

} // namespace

struct DinRailMultipleImagesWebViewer::Impl
{
    DinRailMultipleImagesNWSLiveKit streamer;
    std::unique_ptr<httplib::Server> server;
    std::thread serverThread;
    int port{0};

    std::string url;
    std::string publicUrl;
    std::string roomName;
    std::string serverIdentity;
    std::string apiKey;
    std::string apiSecret;
    std::chrono::seconds tokenValidity{600};
    double depthMin{200.0};
    double depthMax{5000.0};
    ControlOptions fpsControl{};
    ControlOptions widthControl{};

    // URL of the LiveKit server for the browser that made the request
    std::string urlForBrowser(const httplib::Request& request) const
    {
        if (!publicUrl.empty())
        {
            return publicUrl;
        }
        const auto parsed = parseUrl(url);
        const std::string host = hostWithoutPort(request.get_header_value("Host"));
        if (!parsed || !isLoopback(parsed->host) || host.empty())
        {
            return url;
        }
        return parsed->scheme + "://" + host + (parsed->port.empty() ? "" : ":" + parsed->port)
               + parsed->path;
    }

    void createRoutes()
    {
        server = std::make_unique<httplib::Server>();
        // The defaults of httplib let two servers listen on the same port without any error
        server->set_socket_options([](socket_t socket) {
            int enable = 1;
#ifdef _WIN32
            setsockopt(socket,
                       SOL_SOCKET,
                       SO_EXCLUSIVEADDRUSE,
                       reinterpret_cast<const char*>(&enable),
                       sizeof(enable));
#else
            // It only allows to use again a port that was just closed
            setsockopt(socket, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable));
#endif
        });

        for (const dinrail::webviewer::WebAsset& asset : dinrail::webviewer::webAssets())
        {
            const auto serve = [&asset](const httplib::Request&, httplib::Response& response) {
                response.set_header("Cache-Control", "no-cache");
                response.set_content(reinterpret_cast<const char*>(asset.data),
                                     asset.size,
                                     asset.mimeType);
            };
            server->Get(asset.path, serve);
            if (std::string(asset.path) == "/index.html")
            {
                server->Get("/", serve);
            }
        }

        server->Get("/api/health", [](const httplib::Request&, httplib::Response& response) {
            response.set_header("Cache-Control", "no-store");
            response.set_content(R"({"status":"ok"})", "application/json");
        });

        server->Post("/api/session",
                     [this](const httplib::Request& request, httplib::Response& response) {
                         response.set_header("Cache-Control", "no-store");
                         // Browsers only receive images, but they need the data to send RPC
                         const std::string identity
                             = dinrail::livekit_token::createRandomIdentity("viewer-");
                         const std::string token
                             = dinrail::livekit_token::createToken(apiKey,
                                                                   apiSecret,
                                                                   identity,
                                                                   roomName,
                                                                   {.canSubscribe = true,
                                                                    .canPublish = false,
                                                                    .canPublishData = true},
                                                                   tokenValidity);
                         if (token.empty())
                         {
                             response.status = 500;
                             response.set_content(R"({"error":"Cannot create the token"})",
                                                  "application/json");
                             return;
                         }
                         const json body{{"server_url", urlForBrowser(request)},
                                         {"participant_token", token},
                                         {"identity", identity},
                                         {"server_identity", serverIdentity},
                                         {"room_name", roomName},
                                         {"depth_min", depthMin},
                                         {"depth_max", depthMax}};
                         response.set_content(body.dump(), "application/json");
                     });

        server->Get("/api/images", [this](const httplib::Request&, httplib::Response& response) {
            response.set_header("Cache-Control", "no-store");
            const auto source = streamer.describeSource();
            json images = json::array();
            for (const auto& image : source.images)
            {
                images.push_back(
                    {{"name", image.name},
                     {"format", formatName(image.format)},
                     {"width", image.width},
                     {"height", image.height},
                     {"state", stateName(image.state)},
                     {"stamp_ns", image.stamp.time.count()},
                     {"update_rate", image.updateRate ? json(*image.updateRate) : json(nullptr)}});
            }
            const json body{{"attached", source.attached},
                            {"max_fps", source.maxFps},
                            {"fps_options", fpsControl.values},
                            {"default_fps", fpsControl.selected},
                            {"width_options", widthControl.values},
                            {"default_width", widthControl.selected},
                            {"stamp_ns", source.stamp.time.count()},
                            {"images", images}};
            response.set_content(body.dump(), "application/json");
        });
    }

    void stopServer()
    {
        if (server)
        {
            server->stop();
        }
        if (serverThread.joinable())
        {
            serverThread.join();
        }
        server.reset();
        port = 0;
    }
};

DinRailMultipleImagesWebViewer::DinRailMultipleImagesWebViewer()
    : m_impl(std::make_unique<Impl>())
{
}

DinRailMultipleImagesWebViewer::~DinRailMultipleImagesWebViewer()
{
    close();
}

DinRailMultipleImagesNWSLiveKit& DinRailMultipleImagesWebViewer::streamer()
{
    return m_impl->streamer;
}

int DinRailMultipleImagesWebViewer::port() const
{
    return m_impl->port;
}

bool DinRailMultipleImagesWebViewer::open(yarp::os::Searchable& config)
{
    close();
    Impl& impl = *m_impl;

    const int port = config.check("port", yarp::os::Value(8080)).asInt32();
    const std::string bindAddress = readString(config, "bind_address", nullptr, "127.0.0.1");
    if (port < 0 || port > 65535 || bindAddress.empty())
    {
        yCError(MULTIPLEIMAGES_WEB) << "Invalid 'port' or 'bind_address':" << port << bindAddress;
        return false;
    }

    impl.url = readString(config, "url", "LIVEKIT_URL", "ws://127.0.0.1:7880");
    impl.publicUrl = readString(config, "public_url", nullptr, "");
    impl.roomName = readString(config, "room_name", nullptr, "dinrail");
    impl.serverIdentity = readString(config, "server_identity", nullptr, "robot");
    const auto parsedUrl = parseUrl(impl.url);
    if (!parsedUrl)
    {
        yCError(MULTIPLEIMAGES_WEB) << "The parameter 'url' is not valid:" << impl.url;
        return false;
    }
    const auto credentials = dinrail::livekit_token::readCredentials(config, impl.url);
    if (!credentials)
    {
        return false;
    }
    impl.apiKey = credentials->apiKey;
    impl.apiSecret = credentials->apiSecret;

    const double tokenValidity = config.check("token_validity", yarp::os::Value(600.0)).asFloat64();
    impl.depthMin = config.check("depth_min", yarp::os::Value(200.0)).asFloat64();
    impl.depthMax = config.check("depth_max", yarp::os::Value(5000.0)).asFloat64();
    if (!(tokenValidity > 0.0) || !(impl.depthMin >= 0.0) || !(impl.depthMax > impl.depthMin))
    {
        yCError(MULTIPLEIMAGES_WEB) << "Invalid 'token_validity' or 'depth_min' and 'depth_max'";
        return false;
    }
    impl.tokenValidity = std::chrono::seconds(static_cast<std::int64_t>(tokenValidity));

    const auto fpsControl
        = readControlOptions(config, "fps_options", "default_fps", {{1, 5, 10, 15, 30}, 10}, false);
    const auto widthControl = readControlOptions(config,
                                                 "width_options",
                                                 "default_width",
                                                 {{0, 1280, 640, 320}, 640},
                                                 true);
    if (!fpsControl || !widthControl)
    {
        return false;
    }
    impl.fpsControl = *fpsControl;
    impl.widthControl = *widthControl;

    // The part that streams the images joins the room with its own token
    const std::string streamerToken = dinrail::livekit_token::createToken(impl.apiKey,
                                                                          impl.apiSecret,
                                                                          impl.serverIdentity,
                                                                          impl.roomName,
                                                                          {.canSubscribe = true,
                                                                           .canPublish = true,
                                                                           .canPublishData = true},
                                                                          std::chrono::hours(24));
    yarp::os::Property streamerConfig;
    streamerConfig.put("url", impl.url);
    streamerConfig.put("token", streamerToken);
    streamerConfig.put("room_name", impl.roomName);
    streamerConfig.put("fps", config.check("fps", yarp::os::Value(30.0)).asFloat64());
    streamerConfig.put("max_clients", config.check("max_clients", yarp::os::Value(8)).asInt32());
    streamerConfig.put("max_total_pixel_rate",
                       config.check("max_total_pixel_rate", yarp::os::Value(0.0)).asFloat64());
    if (!impl.streamer.open(streamerConfig))
    {
        yCError(MULTIPLEIMAGES_WEB) << "Cannot join the LiveKit room at" << impl.url
                                    << "- is the LiveKit server running? For a first try, "
                                       "start 'livekit-server --dev'";
        return false;
    }

    impl.createRoutes();
    const int boundPort = port == 0 ? impl.server->bind_to_any_port(bindAddress)
                                    : (impl.server->bind_to_port(bindAddress, port) ? port : -1);
    if (boundPort <= 0)
    {
        yCError(MULTIPLEIMAGES_WEB) << "Cannot start the web server on" << bindAddress << ":"
                                    << port << "- is the port already in use?";
        impl.server.reset();
        impl.streamer.close();
        return false;
    }
    impl.port = boundPort;
    impl.serverThread = std::thread([&impl] { impl.server->listen_after_bind(); });
    impl.server->wait_until_ready();

    yCInfo(MULTIPLEIMAGES_WEB) << "Web viewer at http://" << bindAddress << ":" << boundPort;
    return true;
}

bool DinRailMultipleImagesWebViewer::close()
{
    m_impl->stopServer();
    m_impl->streamer.close();
    return true;
}

bool DinRailMultipleImagesWebViewer::attach(yarp::dev::PolyDriver* poly)
{
    return m_impl->streamer.attach(poly);
}

bool DinRailMultipleImagesWebViewer::detach()
{
    return m_impl->streamer.detach();
}
