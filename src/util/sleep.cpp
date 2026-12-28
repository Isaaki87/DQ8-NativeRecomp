// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "util/sleep.hpp"

#include <chrono>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

namespace alchemy::util {

std::uint64_t now_ns() { return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }

void sleep_until_ns(std::uint64_t when) {
    const std::uint64_t now = now_ns();
    if (when <= now) return;
#ifdef _WIN32
    static thread_local const HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    LARGE_INTEGER due;
    due.QuadPart = -static_cast<LONGLONG>((when - now) / 100);  // relativo, en centenas de nanosegundos
    if (timer && due.QuadPart && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) return void(WaitForSingleObject(timer, 1000));
#endif
    std::this_thread::sleep_for(std::chrono::nanoseconds(when - now));
}

void defer_this_thread() {
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
}

void favour_this_thread() {
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
#endif
}

}
