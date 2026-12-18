// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_PRECISE_PERIODIC_THREAD_H
#define DINRAIL_PRECISE_PERIODIC_THREAD_H

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

namespace dinrail::livekit_transport
{

/**
 * @brief Thread that calls a function at a fixed rate, with a precise timer.
 *
 * It replaces yarp::os::PeriodicThread where the rate is high: on Windows the sleep of the system
 * has a resolution of about 15 ms, that limits the rate to about 64 Hz, and the PeriodicThread adds
 * a delay to each cycle. Here the cycles are at fixed times, so a slow one does not delay the next
 * ones, and the missed cycles are not repeated.
 */
class PrecisePeriodicThread
{
public:
    /**
     * @param body Function that is called at each cycle, in the thread.
     */
    explicit PrecisePeriodicThread(std::function<void()> body);
    PrecisePeriodicThread(const PrecisePeriodicThread&) = delete;
    PrecisePeriodicThread& operator=(const PrecisePeriodicThread&) = delete;
    ~PrecisePeriodicThread();

    /**
     * @brief Start the thread. The first cycle is immediate.
     * @return true, also if it was already running (then its period is not changed).
     */
    bool start(std::chrono::duration<double> period);

    /**
     * @brief Stop the thread, and wait until the current cycle is finished. It can be called from
     * the thread itself, that stops at the end of the cycle.
     */
    void stop();

    bool isRunning() const;

private:
    void loop(std::chrono::steady_clock::duration period);

    std::function<void()> m_body;
    std::thread m_thread;
    std::mutex m_mutex;
    std::condition_variable m_condition;
    bool m_stop{false};
};

} // namespace dinrail::livekit_transport

#endif // DINRAIL_PRECISE_PERIODIC_THREAD_H
