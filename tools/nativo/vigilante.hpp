// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Quién escribe en una dirección de la memoria del juego. Solo laboratorio y solo Windows: protege la página, y al fallar una
// escritura la deja pasar instrucción a instrucción. Con el intérprete, `pc` es la instrucción exacta del juego.
#pragma once
#include "ps2/memory.hpp"
#include "ps2/system.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <tuple>
#include <vector>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace alchemy::lab {

struct Watch {
    struct Hit { std::uint64_t count = 0; std::uint32_t before = 0, after = 0; };
    static inline std::set<std::uint32_t> places;
    static inline std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, Hit> hits;  // posición, pc, ra
    static inline std::uint32_t pending = 0, pending_pc = 0, pending_ra = 0, pending_before = 0;
    static inline std::uint8_t *open_page = nullptr;

    static std::uint32_t value(std::uint32_t at) { return *reinterpret_cast<const std::uint32_t *>(ps2::g_ram + at); }
    static std::uint8_t *page(const void *p) { return reinterpret_cast<std::uint8_t *>(reinterpret_cast<std::uintptr_t>(p) & ~std::uintptr_t{4095}); }
    static void protect(std::uint8_t *p, DWORD mode) { DWORD old; VirtualProtect(p, 4096, mode, &old); }

    static LONG CALLBACK handler(EXCEPTION_POINTERS *e) {
        auto &r = *e->ExceptionRecord;
        if (r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r.ExceptionInformation[0] == 1) {
            const auto *at = reinterpret_cast<std::uint8_t *>(r.ExceptionInformation[1]);
            if (at < ps2::g_ram || at >= ps2::g_ram + ps2::kRamSize) return EXCEPTION_CONTINUE_SEARCH;
            const auto offset = static_cast<std::uint32_t>(at - ps2::g_ram);
            pending = 0;
            for (const auto w : places)
                if (w + 4 > offset && w < offset + 16) pending = w;
            if (pending) pending_pc = ps2::g_cpu.pc, pending_ra = static_cast<std::uint32_t>(ps2::g_cpu.r[31].w[0]), pending_before = value(pending);
            open_page = page(at);
            protect(open_page, PAGE_READWRITE);
            e->ContextRecord->EFlags |= 0x100;
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        if (r.ExceptionCode == EXCEPTION_SINGLE_STEP && open_page) {
            if (pending) {
                auto &h = hits[{pending, pending_pc, pending_ra}];
                ++h.count, h.before = pending_before, h.after = value(pending);
            }
            protect(open_page, PAGE_READONLY);
            open_page = nullptr;
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
    static void start(const std::vector<std::uint32_t> &at) {
        places.insert(at.begin(), at.end());
        AddVectoredExceptionHandler(1, handler);
        for (const auto w : places) protect(page(ps2::g_ram + w), PAGE_READONLY);
    }
    static void stop() {
        for (const auto w : places) protect(page(ps2::g_ram + w), PAGE_READWRITE);
    }
};

}
