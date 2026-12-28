// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// WAV estéreo a 48 kHz que se escribe sobre la marcha: enteros de 16 bits o coma flotante de 32. La longitud se corrige al cerrar.
#pragma once
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <type_traits>

namespace alchemy::audio {

template <typename Sample>
class WavWriter {
    static_assert(std::is_same_v<Sample, std::int16_t> || std::is_same_v<Sample, float>);

public:
    WavWriter() = default;
    explicit WavWriter(const std::filesystem::path &p) {
        if (!p.empty()) file_.open(p, std::ios::binary), header();
    }
    ~WavWriter() {
        if (file_.is_open()) file_.seekp(0), header();
    }
    bool good() const { return file_.good(); }
    void add(const Sample *stereo, std::size_t frames) {
        if (!file_.is_open()) return;
        const std::size_t n = frames * 2 * sizeof(Sample);
        file_.write(reinterpret_cast<const char *>(stereo), static_cast<std::streamsize>(n)), bytes_ += static_cast<std::uint32_t>(n);
    }

private:
    void header() {
        constexpr std::uint32_t kRate = 48000, kFrame = 2 * sizeof(Sample), kFormat = std::is_same_v<Sample, float> ? 3 : 1;
        const std::uint32_t h[] = {0x46464952u, 36 + bytes_, 0x45564157u, 0x20746D66u, 16, 0x20000u | kFormat, kRate, kRate * kFrame, sizeof(Sample) * 8u << 16 | kFrame, 0x61746164u, bytes_};
        file_.write(reinterpret_cast<const char *>(h), sizeof h);
    }
    std::ofstream file_;
    std::uint32_t bytes_ = 0;
};

}
