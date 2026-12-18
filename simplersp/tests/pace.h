/*
 * A sleep that ends on time. Windows ends an ordinary one at the next tick of its timer, up to
 * 15.6 ms late. A receiver made of such sleeps sends its packets in bursts, as no real one does,
 * and a program made of them is never in a hurry.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef SIMPLERSP_PACE_H
#define SIMPLERSP_PACE_H

#include <chrono>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
/* empty macros from 16 bit times, and good names */
#undef near
#undef far
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION /* Windows 10 from 1803 */
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

inline void sleep_on_time(std::chrono::steady_clock::time_point until)
{
#ifdef _WIN32
    struct Timer {
        HANDLE handle = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        ~Timer() { if (handle) CloseHandle(handle); }
    };
    thread_local const Timer timer;

    while (timer.handle) {
        const auto left = std::chrono::duration_cast<std::chrono::nanoseconds>(until - std::chrono::steady_clock::now());
        LARGE_INTEGER due;

        if (left.count() <= 0) return;
        /* in 100 ns, negative for a time from now */
        due.QuadPart = -(left.count() / 100 + 1);
        if (!SetWaitableTimer(timer.handle, &due, 0, nullptr, nullptr, FALSE)
            || WaitForSingleObject(timer.handle, INFINITE) != WAIT_OBJECT_0)
            break;
    }
#endif
    std::this_thread::sleep_until(until);
}

#endif
