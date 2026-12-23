// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_PRECISE_SLEEP_H
#define DINRAIL_PRECISE_SLEEP_H

#include <chrono>

namespace dinrail::livekit_transport
{

/**
 * @brief Sleep for the given time, with a resolution of about a millisecond or better.
 *
 * On Windows `std::this_thread::sleep_for` has the resolution of the system timer, that is
 * about 15 ms unless another program changed it, so a high resolution timer is used.
 */
void preciseSleep(std::chrono::nanoseconds duration);

} // namespace dinrail::livekit_transport

#endif // DINRAIL_PRECISE_SLEEP_H
