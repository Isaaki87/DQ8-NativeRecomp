// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "zing/playing.hpp"
#include "util/files.hpp"
#include "util/sleep.hpp"

#include <algorithm>
#include <cstring>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace alchemy::zing {
namespace {
// Con número de versión: par, quieto; impar, a medio escribir.
struct Shared { std::atomic<std::uint32_t> version; Health health; };
#ifdef _WIN32
constexpr const wchar_t *kName = L"Local\\DQ8NativeRecomp.Jugando", *kMap = L"Local\\DQ8NativeRecomp.Estado";
#endif
}

Playing::Playing() {
#ifdef _WIN32
    mutex_ = CreateMutexW(nullptr, FALSE, kName);
    map_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared), kMap);
    if (map_) view_ = MapViewOfFile(map_, FILE_MAP_WRITE, 0, 0, sizeof(Shared));
#endif
}
Playing::~Playing() {
#ifdef _WIN32
    if (view_) UnmapViewOfFile(view_);
    if (map_) CloseHandle(map_);
    if (mutex_) CloseHandle(mutex_);
#endif
}

void Playing::field(std::uint64_t now_ns, double slack_ms, std::uint64_t troubles, double sound, bool movie, bool wide, const std::string &last) {
    if (!view_) return;
    worst_ = std::min(worst_, static_cast<float>(slack_ms));
    Health h;
    h.beat_ns = now_ns, h.fields = ++fields_, h.troubles = static_cast<std::uint32_t>(troubles), h.sound = static_cast<float>(sound), h.movie = movie, h.wide = wide, h.slack_ms = std::min(worst_, previous_);
    std::memcpy(h.last, last.data(), std::min(last.size(), sizeof h.last - 1));
    if (fields_ % 25 == 0) previous_ = worst_, worst_ = 20;
    auto &s = *static_cast<Shared *>(view_);
    const std::uint32_t v = s.version.load(std::memory_order_relaxed) | 1;
    s.version.store(v, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    s.health = h;
    s.version.store(v + 1, std::memory_order_release);
}

bool Playing::now() {
#ifdef _WIN32
    if (const HANDLE h = OpenMutexW(SYNCHRONIZE, FALSE, kName)) return CloseHandle(h), true;
#endif
    return false;
}

std::optional<Health> Playing::health() {
#ifdef _WIN32
    const HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, kMap);
    if (!map) return {};
    std::optional<Health> out;
    if (const auto *s = static_cast<const Shared *>(MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(Shared)))) {
        for (int i = 0; i < 20 && !out; ++i) {
            const std::uint32_t a = s->version.load(std::memory_order_acquire);
            const Health h = s->health;
            std::atomic_thread_fence(std::memory_order_acquire);
            if (!(a & 1) && a && s->version.load(std::memory_order_relaxed) == a) out = h;
        }
        UnmapViewOfFile(s);
    }
    CloseHandle(map);
    if (out) out->last[sizeof out->last - 1] = 0;
    return out;
#else
    return {};
#endif
}

bool accompany(const std::filesystem::path &iso, const std::filesystem::path &store, int height, int fps, const std::string &aspect, const std::string &profile, bool on_battery, std::string &error) {
#ifdef _WIN32
    wchar_t self[32768];
    GetModuleFileNameW(nullptr, self, 32768);
    const auto exe = std::filesystem::path(self).parent_path() / "alchemy_zing.exe";
    std::error_code ec;
    if (!std::filesystem::exists(exe, ec)) return error = "falta alchemy_zing.exe", false;
    const auto quoted = [](const std::filesystem::path &p) { return L"\"" + std::filesystem::absolute(p).wstring() + L"\""; };
    std::wstring line = quoted(exe) + L" generar --acompanar --iso " + quoted(iso) + L" --dir " + quoted(store) + L" --calidad " + std::to_wstring(height) + L" --fps " + std::to_wstring(fps) + L" --aspecto " + std::wstring(aspect.begin(), aspect.end()) + L" --perfil " +
                        std::wstring(profile.begin(), profile.end());
    if (on_battery) line += L" --con-bateria";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | IDLE_PRIORITY_CLASS, nullptr, nullptr, &si, &pi)) return error = "no arranca alchemy_zing.exe: " + std::to_string(GetLastError()), false;
    CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
    return true;
#else
    (void)iso, (void)store, (void)height, (void)fps, (void)aspect, (void)profile, (void)on_battery;
    return error = "solo en Windows", false;
#endif
}

}
