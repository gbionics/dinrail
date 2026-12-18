// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "LiveKitToken.h"

#include <nlohmann/json.hpp>

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <yarp/os/LogComponent.h>
#include <yarp/os/LogStream.h>
#include <yarp/os/Value.h>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <regex>

namespace dinrail::livekit_token
{

namespace
{

YARP_LOG_COMPONENT(LIVEKIT_TOKEN, "dinrail.devices.multipleimages_livekit.token")

std::string readParameterOrEnvironment(yarp::os::Searchable& config,
                                       const char* parameter,
                                       const char* environmentVariable,
                                       const std::string& fallback)
{
    if (config.check(parameter))
    {
        return config.find(parameter).asString();
    }
    if (const char* value = std::getenv(environmentVariable); value != nullptr && *value != 0)
    {
        return value;
    }
    return fallback;
}

std::string base64Url(const unsigned char* data, std::size_t size)
{
    static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456"
                                       "789-_";
    std::string out;
    out.reserve((size + 2) / 3 * 4);
    for (std::size_t i = 0; i < size; i += 3)
    {
        const std::uint32_t chunk = (std::uint32_t{data[i]} << 16)
                                    | (i + 1 < size ? std::uint32_t{data[i + 1]} << 8 : 0)
                                    | (i + 2 < size ? std::uint32_t{data[i + 2]} : 0);
        out += alphabet[(chunk >> 18) & 0x3F];
        out += alphabet[(chunk >> 12) & 0x3F];
        // The padding is omitted
        if (i + 1 < size)
        {
            out += alphabet[(chunk >> 6) & 0x3F];
        }
        if (i + 2 < size)
        {
            out += alphabet[chunk & 0x3F];
        }
    }
    return out;
}

std::string base64Url(const std::string& text)
{
    return base64Url(reinterpret_cast<const unsigned char*>(text.data()), text.size());
}

} // namespace

std::string createToken(const std::string& apiKey,
                        const std::string& apiSecret,
                        const std::string& identity,
                        const std::string& room,
                        const Grants& grants,
                        std::chrono::seconds validity)
{
    if (apiKey.empty() || apiSecret.empty() || identity.empty() || room.empty())
    {
        return {};
    }

    const auto now = std::chrono::duration_cast<std::chrono::seconds>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count();
    const nlohmann::json header{{"alg", "HS256"}, {"typ", "JWT"}};
    const nlohmann::json payload{{"iss", apiKey},
                                 {"sub", identity},
                                 {"iat", now},
                                 {"nbf", now},
                                 {"exp", now + validity.count()},
                                 {"video",
                                  {{"room", room},
                                   {"roomJoin", true},
                                   {"canSubscribe", grants.canSubscribe},
                                   {"canPublish", grants.canPublish},
                                   {"canPublishData", grants.canPublishData}}}};

    const std::string signingInput = base64Url(header.dump()) + "." + base64Url(payload.dump());

    std::array<unsigned char, EVP_MAX_MD_SIZE> signature{};
    unsigned int signatureSize = 0;
    if (HMAC(EVP_sha256(),
             apiSecret.data(),
             static_cast<int>(apiSecret.size()),
             reinterpret_cast<const unsigned char*>(signingInput.data()),
             signingInput.size(),
             signature.data(),
             &signatureSize)
        == nullptr)
    {
        return {};
    }
    return signingInput + "." + base64Url(signature.data(), signatureSize);
}

std::string createRandomIdentity(const std::string& prefix)
{
    std::array<unsigned char, 8> bytes{};
    if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1)
    {
        return {};
    }
    static constexpr char hex[] = "0123456789abcdef";
    std::string identity = prefix;
    for (const unsigned char byte : bytes)
    {
        identity += hex[byte >> 4];
        identity += hex[byte & 0x0F];
    }
    return identity;
}

bool isLocalHost(const std::string& host)
{
    return host == "127.0.0.1" || host == "localhost" || host == "::1" || host == "[::1]"
           || host == "0.0.0.0";
}

std::optional<Credentials> readCredentials(yarp::os::Searchable& config, const std::string& url)
{
    Credentials credentials{readParameterOrEnvironment(config, "api_key", "LIVEKIT_API_KEY", ""),
                            readParameterOrEnvironment(config,
                                                       "api_secret",
                                                       "LIVEKIT_API_SECRET",
                                                       "")};
    if (credentials.apiKey.empty() && credentials.apiSecret.empty())
    {
        static const std::regex pattern(R"(^[a-zA-Z][a-zA-Z0-9+.-]*://(\[[^\]]+\]|[^/:]+).*$)");
        std::smatch match;
        if (std::regex_match(url, match, pattern) && isLocalHost(match[1]))
        {
            yCWarning(LIVEKIT_TOKEN) << "No api_key and api_secret: using the defaults of "
                                        "'livekit-server --dev'";
            return Credentials{"devkey", "secret"};
        }
    }
    if (credentials.apiKey.empty() || credentials.apiSecret.empty())
    {
        yCError(LIVEKIT_TOKEN) << "The parameters 'api_key' and 'api_secret' (or the environment "
                                  "variables LIVEKIT_API_KEY and LIVEKIT_API_SECRET) are required "
                                  "to create the token";
        return std::nullopt;
    }
    return credentials;
}

std::optional<Connection> readConnection(yarp::os::Searchable& config,
                                         const std::string& defaultIdentity,
                                         const Grants& grants)
{
    Connection connection;
    connection.url
        = readParameterOrEnvironment(config, "url", "LIVEKIT_URL", "ws://127.0.0.1:7880");
    connection.token = readParameterOrEnvironment(config, "token", "LIVEKIT_TOKEN", "");
    connection.roomName = config.check("room_name") ? config.find("room_name").asString() : "";
    if (!connection.token.empty())
    {
        return connection;
    }

    const auto credentials = readCredentials(config, connection.url);
    if (!credentials)
    {
        yCError(LIVEKIT_TOKEN) << "Or set the parameter 'token' (or the environment variable "
                                  "LIVEKIT_TOKEN) with the token of the participant";
        return std::nullopt;
    }
    std::string identity = config.check("identity") ? config.find("identity").asString()
                                                    : defaultIdentity;
    if (identity.empty())
    {
        identity = createRandomIdentity("client-");
    }
    connection.token = createToken(credentials->apiKey,
                                   credentials->apiSecret,
                                   identity,
                                   connection.roomName.empty() ? "dinrail" : connection.roomName,
                                   grants,
                                   std::chrono::hours(24));
    if (connection.token.empty())
    {
        yCError(LIVEKIT_TOKEN) << "Cannot create the token, the identity is not valid";
        return std::nullopt;
    }
    return connection;
}

} // namespace dinrail::livekit_token
