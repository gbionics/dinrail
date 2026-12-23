// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "PreciseSleep.h"

#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

namespace dinrail::livekit_transport
{

#ifdef _WIN32
namespace
{
// A timer for each thread that sleeps, that is closed when the thread ends
struct HighResolutionTimer
{
    HighResolutionTimer()
        : handle(CreateWaitableTimerExW(nullptr,
                                        nullptr,
                                        CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                        TIMER_ALL_ACCESS))
    {
    }

    ~HighResolutionTimer()
    {
        if (handle != nullptr)
        {
            CloseHandle(handle);
        }
    }

    HANDLE handle;
};
} // namespace

void preciseSleep(std::chrono::nanoseconds duration)
{
    if (duration <= std::chrono::nanoseconds::zero())
    {
        return;
    }
    thread_local HighResolutionTimer timer;
    if (timer.handle != nullptr)
    {
        // Negative values are relative times, in units of 100 ns
        LARGE_INTEGER dueTime;
        dueTime.QuadPart = -static_cast<LONGLONG>(duration.count() / 100);
        if (SetWaitableTimerEx(timer.handle, &dueTime, 0, nullptr, nullptr, nullptr, 0)
            && WaitForSingleObject(timer.handle, INFINITE) == WAIT_OBJECT_0)
        {
            return;
        }
    }
    std::this_thread::sleep_for(duration);
}
#else
void preciseSleep(std::chrono::nanoseconds duration)
{
    std::this_thread::sleep_for(duration);
}
#endif

} // namespace dinrail::livekit_transport
