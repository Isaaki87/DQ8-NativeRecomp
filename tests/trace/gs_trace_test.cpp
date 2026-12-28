// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Graba tráfico GS sintético a mitad de ejecución y lo repite en la referencia de CPU de IronGS: la instantánea debe
// reproducir la memoria exacta del runtime y los registros que afectan al dibujo. --inyectar estropea un byte.
#include "cpuref/cpuref_replay.hpp"
#include "gs/gif.hpp"
#include "gs/gs.hpp"
#include "trace/gs_trace.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>

using namespace coregs;

namespace {
int g_failures = 0;
void check(bool ok, const char *what) { std::printf("%s %s\n", ok ? "ok  " : "FALLA", what), g_failures += !ok; }
void ad(std::uint64_t reg, std::uint64_t value) {
    const std::uint64_t q[4] = {1 | 0x8000u | (1ull << 60), 0xE, value, reg};
    ps2::gif::transfer(3, reinterpret_cast<const std::uint8_t *>(q), 2);
}
// Un sprite sin textura de 8 x 8: igual en cualquier rasterizador correcto.
void sprite(std::uint32_t x, std::uint32_t y, std::uint32_t colour) {
    ad(0x00, 6), ad(0x01, colour);
    ad(0x05, x * 16 | (std::uint64_t{y * 16} << 16)), ad(0x05, (x + 8) * 16 | (std::uint64_t{(y + 8) * 16} << 16));
}
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    ps2::gs::init();
    ps2::gif::reset();
    std::mt19937 rng(7);
    std::uint8_t *m = ps2::gs::memory();
    for (std::size_t i = 0; i < ps2::gs::kMemorySize; i += 4) {
        const std::uint32_t w = rng();
        std::memcpy(m + i, &w, 4);
    }
    // Estado previo a la traza: solo la instantánea puede llevarlo al fichero.
    ad(0x4C, 4ull << 16), ad(0x4E, 128 | (1ull << 32)), ad(0x40, (200ull << 16) | (200ull << 48)), ad(0x18, 0), ad(0x47, (1ull << 16) | (1ull << 17)), ad(0x1A, 1);

    {
        alchemy::trace::GsTrace cold(argv[1], 0, 1);
        cold.vblank(false);
        check(cold.finished() && !cold.failed(), "traza desde el encendido");
    }
    alchemy::trace::GsTrace mid(argv[1], 1, 2);
    mid.start_at_next();
    ps2::gs::set_observer(&mid, false);
    mid.vblank(false);  // instantánea
    const std::uint64_t snapshot = mid.snapshot_hash();
    sprite(16, 16, 0x80112233), sprite(196, 40, 0x80445566);  // el segundo sale del recorte
    mid.vblank(true);
    const std::vector<std::uint8_t> after(m, m + ps2::gs::kMemorySize);
    mid.vblank(false);
    ps2::gs::set_observer(nullptr, false);
    check(mid.finished() && !mid.failed(), "traza a mitad de ejecucion");

    std::ifstream f(argv[1], std::ios::binary);
    std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(f), {}};
    f.close();
    std::remove(argv[1]);
    if (argc > 2) bytes[bytes.size() / 2] ^= 1;
    cpuref::CpuRenderer renderer;
    cpuref::ReplaySummary summary;
    std::string error;
    std::vector<std::uint64_t> hashes;
    bool equal = false;
    const bool ok = cpuref::ReplayCaptureV2(bytes, renderer, summary, [&](std::uint64_t, const cpuref::FrameImage &) {
        const auto &b = renderer.Memory().Local().bytes();
        hashes.push_back(cpuref::HashLocalMemory(b.data(), ps2::gs::kMemorySize));
        if (hashes.size() == 2) equal = !std::memcmp(b.data(), after.data(), after.size());
    }, error);
    if (!ok) std::printf("     %s\n", error.c_str());
    check(ok && summary.frames == 3, "IronGS lee la traza completa");
    check(!hashes.empty() && hashes[0] == snapshot, "la instantanea reproduce los 4 MiB exactos");
    check(equal, "dos sprites posteriores, uno recortado, dejan la misma memoria en runtime y referencia");
    return g_failures ? 1 : 0;
}
