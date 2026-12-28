// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launcher/music.hpp"
#include "audio/device.hpp"
#include "launcher/disc.hpp"
#include "util/sleep.hpp"

#include <algorithm>
#include <cstdio>

namespace alchemy::launcher {

void Music::play(const std::filesystem::path &iso, const std::string &track, double fade_in) {
    if (running_.load() && !stopping_.load()) return;
    cut();
    if (iso.empty() || track.empty()) return;
    stopping_ = false, running_ = true;
    thread_ = std::thread([this, iso, track, fade_in] { run(iso, track, fade_in); });
}

void Music::cut() {
    if (!thread_.joinable()) return;
    if (!stopping_.load()) fade_out_ = 0.05, stopping_ = true;
    thread_.join();
}

void Music::run(std::filesystem::path iso, std::string name, double fade_in) {
    try {
        Track track(iso, name);
        audio::EchoStream stream(audio::kRate / 5);  // 200 ms: aquí no hay prisa y así el hilo despierta poco
        audio::Device device(stream, 1.0f);
        constexpr std::size_t kChunk = audio::kRate / 25;
        std::int16_t pcm[kChunk * 2];
        double gain = 0;
        float volume = volume_.load();
        std::uint64_t given = 0;
        while (true) {
            const bool ending = stopping_.load();
            const double step = ending ? -1.0 / std::max(fade_out_.load(), 0.01) : 1.0 / std::max(fade_in, 0.01);
            if (ending && gain <= 0) break;
            while (given < stream.stats().out + audio::kRate / 4) {
                track.read(pcm, kChunk);
                for (std::size_t i = 0; i < kChunk; ++i) {
                    gain = std::clamp(gain + step / audio::kRate, 0.0, 1.0), volume += (volume_.load() - volume) * 0.0005f;
                    const double k = gain * gain * volume;
                    pcm[i * 2] = static_cast<std::int16_t>(pcm[i * 2] * k), pcm[i * 2 + 1] = static_cast<std::int16_t>(pcm[i * 2 + 1] * k);
                }
                stream.push(pcm, kChunk), given += kChunk;
            }
            util::sleep_until_ns(util::now_ns() + 40'000'000);
        }
        util::sleep_until_ns(util::now_ns() + 260'000'000);  // lo que ya estaba en la cola, que es silencio
    } catch (const std::exception &e) { std::fprintf(stderr, "[musica] %s\n", e.what()); }
    running_ = false;
}

}
