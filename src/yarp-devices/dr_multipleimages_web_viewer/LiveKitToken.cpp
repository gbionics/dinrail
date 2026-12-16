// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "LiveKitToken.h"

#include <nlohmann/json.hpp>

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <array>
#include <cstdint>

namespace dinrail::livekit_token
{

namespace
{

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

} // namespace dinrail::livekit_token
