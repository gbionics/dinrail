// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_LIVEKIT_TOKEN_H
#define DINRAIL_LIVEKIT_TOKEN_H

#include <chrono>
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

} // namespace dinrail::livekit_token

#endif // DINRAIL_LIVEKIT_TOKEN_H
