// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Descodifica una pista .mwv de Level-5 (RIFF, formato 0x555) desde la ISO del usuario, sin pasar por el juego: es la referencia con la que
// se compara lo que suena. Los predictores vienen en la pista y la tabla de 32 escalas se lee del ELF del usuario.
//
//   alchemy_mwv ELF ISO DESPLAZAMIENTO BYTES SALIDA.pcm      PCM de 16 bits; escribe canales, frecuencia, muestras y bucle por stdout
//
// Cada bloque son 18 bytes por canal: 16 bits de cabecera (5 predictor, 5 escala positiva, 5 escala negativa) y 32 muestras de 4 bits, el nibble alto primero.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>

namespace {
constexpr int kSamples = 32, kBytes = 18;
constexpr std::uint32_t kScaleHead[4] = {0x1000, 0x144E, 0x19C5, 0x20B4};  // para encontrar la tabla sin fijar una dirección

template <typename T>
T at(const std::vector<char> &b, std::size_t p) {
    T v{};
    if (p + sizeof v > b.size()) std::fprintf(stderr, "pista truncada\n"), std::exit(1);
    std::memcpy(&v, b.data() + p, sizeof v);
    return v;
}
}

int main(int argc, char **argv) {
    if (argc != 6) return std::fprintf(stderr, "uso: alchemy_mwv ELF ISO DESPLAZAMIENTO BYTES SALIDA.pcm\n"), 2;
    std::ifstream elf_file(argv[1], std::ios::binary), iso(argv[2], std::ios::binary);
    const std::vector<char> elf{std::istreambuf_iterator<char>(elf_file), {}};
    std::vector<char> b(std::strtoull(argv[4], nullptr, 0));
    if (!iso.seekg(static_cast<std::streamoff>(std::strtoull(argv[3], nullptr, 0))) || !iso.read(b.data(), static_cast<std::streamsize>(b.size()))) return std::fprintf(stderr, "no se puede leer la ISO\n"), 1;
    std::size_t scales = 0;
    for (std::size_t p = 0; p + 128 <= elf.size() && !scales; p += 4)
        if (!std::memcmp(elf.data() + p, kScaleHead, sizeof kScaleHead)) scales = p;
    if (!scales) return std::fprintf(stderr, "el ELF no tiene la tabla de escalas\n"), 1;
    if (std::memcmp(b.data(), "RIFF", 4) || at<std::uint16_t>(b, 20) != 0x555) return std::fprintf(stderr, "no es una pista 0x555\n"), 1;
    const int channels = at<std::uint16_t>(b, 22);
    const std::uint32_t rate = at<std::uint32_t>(b, 24);
    std::size_t filters = 0, data = 0, bytes = 0;
    std::int32_t loop = -1;
    float volume = 1;
    for (std::size_t p = 12; !data;) {
        const std::uint32_t n = at<std::uint32_t>(b, p + 4);
        if (!std::memcmp(b.data() + p, "pflt", 4)) filters = p + 16;
        if (!std::memcmp(b.data() + p, "ctrl", 4)) {
            if (at<std::uint32_t>(b, p + 8)) loop = at<std::int32_t>(b, p + 12);
            volume = at<float>(b, p + 16);
        }
        if (!std::memcmp(b.data() + p, "data", 4)) data = p + 8, bytes = std::min<std::size_t>(n, b.size() - data);
        p += 8 + n;
    }
    const std::size_t blocks = bytes / (kBytes * channels);
    std::vector<std::int16_t> out(blocks * kSamples * channels);
    for (int c = 0; c < channels; ++c) {
        std::int64_t h[3] = {};
        for (std::size_t k = 0; k < blocks; ++k) {
            const std::size_t p = data + (k * channels + c) * kBytes;
            const auto head = at<std::uint16_t>(b, p);
            const std::size_t f = filters + (head >> 10 & 31) * 12;
            const std::int64_t f0 = at<std::int32_t>(b, f), f1 = at<std::int32_t>(b, f + 4), f2 = at<std::int32_t>(b, f + 8);
            const std::int64_t up = at<std::int32_t>(elf, scales + (head >> 5 & 31) * 4), down = at<std::int32_t>(elf, scales + (head & 31) * 4);
            for (int i = 0; i < kSamples; ++i) {
                const int nibble = static_cast<std::uint8_t>(b[p + 2 + i / 2]) >> (~i & 1) * 4 & 15, s = nibble - (nibble & 8) * 2;
                const std::int64_t v = std::clamp<std::int64_t>((s * (s > 0 ? up : down) - (h[0] * f0 + h[1] * f1 + h[2] * f2)) >> 12, -32768, 32767);
                h[2] = h[1], h[1] = h[0], h[0] = v;
                out[(k * kSamples + i) * channels + c] = static_cast<std::int16_t>(v);
            }
        }
    }
    std::ofstream(argv[5], std::ios::binary).write(reinterpret_cast<const char *>(out.data()), static_cast<std::streamsize>(out.size() * 2));
    std::printf("canales=%d frecuencia=%u muestras=%zu bucle=%d volumen=%.6f\n", channels, rate, blocks * kSamples, loop, volume);
}
