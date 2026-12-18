// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "PrecisePeriodicThread.h"

#include "PreciseSleep.h"

#include <utility>

namespace dinrail::livekit_transport
{

PrecisePeriodicThread::PrecisePeriodicThread(std::function<void()> body)
    : m_body(std::move(body))
{
}

PrecisePeriodicThread::~PrecisePeriodicThread()
{
    stop();
}

bool PrecisePeriodicThread::start(std::chrono::duration<double> period)
{
    if (isRunning())
    {
        return true;
    }
    if (!(period.count() > 0.0))
    {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = false;
    }
    m_thread = std::thread(&PrecisePeriodicThread::loop,
                           this,
                           std::chrono::round<std::chrono::steady_clock::duration>(period));
    return true;
}

void PrecisePeriodicThread::stop()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
    }
    m_condition.notify_all();
    if (m_thread.joinable() && m_thread.get_id() != std::this_thread::get_id())
    {
        m_thread.join();
    }
}

bool PrecisePeriodicThread::isRunning() const
{
    return m_thread.joinable();
}

void PrecisePeriodicThread::loop(std::chrono::steady_clock::duration period)
{
    // The wait of the condition variable has the resolution of the system timer, so it only covers
    // the time until the last part of the period, that is slept with the precise timer.
    constexpr auto kPreciseMargin = std::chrono::milliseconds(20);
    auto next = std::chrono::steady_clock::now();
    std::unique_lock<std::mutex> lock(m_mutex);
    while (!m_stop)
    {
        lock.unlock();
        m_body();
        lock.lock();

        next += period;
        auto now = std::chrono::steady_clock::now();
        if (next < now)
        {
            // Late: the missed cycles are not repeated
            next = now;
        }
        if (next - now > kPreciseMargin)
        {
            m_condition.wait_until(lock, next - kPreciseMargin, [this] { return m_stop; });
            if (m_stop)
            {
                break;
            }
            now = std::chrono::steady_clock::now();
        }
        if (next > now)
        {
            lock.unlock();
            preciseSleep(next - now);
            lock.lock();
        }
    }
}

} // namespace dinrail::livekit_transport
