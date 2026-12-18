// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_LIVEKIT_TOKEN_H
#define DINRAIL_LIVEKIT_TOKEN_H

#include <yarp/os/Searchable.h>

#include <chrono>
#include <optional>
#include <string>

namespace dinrail::livekit_token
{

/**
 * @brief Permissions granted to the participant of a LiveKit token.
 */
struct Grants
{
    bool canSubscribe{true};
    bool canPublish{false};
    bool canPublishData{false};
};

/**
 * @brief Create the access token of a participant, signed with the API secret of the LiveKit
 * server.
 *
 * The token is a JWT (HS256) as described in
 * https://docs.livekit.io/frontends/reference/tokens-grants/. Its expiration only limits the time
 * in which it can be used to join the room, it does not disconnect a participant that is already
 * connected.
 *
 * @param apiKey API key of the LiveKit server, used as issuer.
 * @param apiSecret API secret of the LiveKit server, used to sign the token. It is never part of
 * the token.
 * @param identity Identity of the participant, that must be unique in the room.
 * @param room Name of the room that the participant can join.
 * @param grants Permissions of the participant.
 * @param validity Time in which the token can be used to join.
 * @return The token, or an empty string if it cannot be created.
 */
std::string createToken(const std::string& apiKey,
                        const std::string& apiSecret,
                        const std::string& identity,
                        const std::string& room,
                        const Grants& grants,
                        std::chrono::seconds validity);

/**
 * @brief Create a random identity with the given prefix, for example `viewer-3f9a...`.
 * @return The identity, or an empty string if the system has no source of randomness.
 */
std::string createRandomIdentity(const std::string& prefix);

/**
 * @brief Check if a host (without the port) is on this machine, for example `127.0.0.1`.
 */
bool isLocalHost(const std::string& host);

/**
 * @brief API key and secret of a LiveKit server.
 */
struct Credentials
{
    std::string apiKey;
    std::string apiSecret;
};

/**
 * @brief Read the credentials of a LiveKit server from the parameters `api_key` and `api_secret`,
 * or from the environment variables `LIVEKIT_API_KEY` and `LIVEKIT_API_SECRET`.
 *
 * If they are not set and the server is on this machine, the default ones of `livekit-server --dev`
 * (`devkey` and `secret`) are used, with a warning.
 *
 * @param config Parameters of the device.
 * @param url URL of the LiveKit server.
 * @return The credentials, or `std::nullopt` (after logging the reason) if they are missing.
 */
std::optional<Credentials> readCredentials(yarp::os::Searchable& config, const std::string& url);

/**
 * @brief How a device connects to a LiveKit room.
 */
struct Connection
{
    std::string url;
    std::string token;
    // Room that the token must be for, empty if it is not specified
    std::string roomName;
};

/**
 * @brief Read how a device connects to the room, from its parameters.
 *
 * - `url`, or the environment variable `LIVEKIT_URL`, or `ws://127.0.0.1:7880`;
 * - `room_name`, the room that the device checks to be connected to, `dinrail` if the token is
 * created;
 * - `token`, or the environment variable `LIVEKIT_TOKEN`. If there is none, the token is created,
 * with the credentials of readCredentials(), the `identity` parameter or `defaultIdentity` (a
 * random identity with prefix `client-` if it is empty), valid for 24 hours.
 *
 * @param config Parameters of the device.
 * @param defaultIdentity Identity of the device if the token is created and `identity` is not set.
 * @param grants Permissions of the token, if it is created.
 * @return The connection, or `std::nullopt` (after logging the reason) if the device cannot
 * connect.
 */
std::optional<Connection> readConnection(yarp::os::Searchable& config,
                                         const std::string& defaultIdentity,
                                         const Grants& grants);

} // namespace dinrail::livekit_token

#endif // DINRAIL_LIVEKIT_TOKEN_H
