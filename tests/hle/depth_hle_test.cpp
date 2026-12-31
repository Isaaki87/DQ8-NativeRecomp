// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// DepthHLE sin juego ni gráfica: paquetes GIF escritos a mano y valores de profundidad conocidos de antemano.
#include "hle/depth_hle.hpp"
#include "hw_gs_registers.hpp"

#include <cstdio>
#include <cstring>
#include <vector>

using coregs::hle::DepthHle;
namespace {
int bad = 0, done = 0;
void check(bool ok, const char *what) { ++done; if (!ok) ++bad; std::printf("%s %s\n", ok ? "bien " : "FALLO", what); }

struct Packet {
    std::vector<std::uint64_t> q;
    void regs(std::initializer_list<std::pair<std::uint64_t, std::uint64_t>> list) {  // GIFtag PACKED, A+D
        q.push_back(list.size() | 1ull << 15 | 1ull << 60), q.push_back(0xE);
        for (const auto &[reg, value] : list) q.push_back(value), q.push_back(reg);
    }
    void image(const std::vector<std::uint32_t> &data) {
        q.push_back(data.size() / 4 | 1ull << 15 | 2ull << 58), q.push_back(0);
        const std::size_t at = q.size();
        q.resize(at + data.size() / 2);
        std::memcpy(&q[at], data.data(), data.size() * 4);
    }
    void to(DepthHle &d) { d.gif(2, q.data(), q.size() * 8), q.clear(); }
};
constexpr std::uint64_t kZ = 64, kTexture = 6400;  // página del búfer de profundidad; bloque de la textura
std::uint64_t xyz(int x, int y, std::uint32_t z) { return static_cast<std::uint64_t>(x * 16) | static_cast<std::uint64_t>(y * 16) << 16 | static_cast<std::uint64_t>(z) << 32; }
void sprite(Packet &p, std::uint64_t test, int x0, int y0, int x1, int y1, std::uint32_t z, std::uint64_t prim = 6) {
    // UV en 1/16: un téxel por píxel desde (0, 0)
    p.regs({{0x47, test}, {0x00, prim}, {0x01, 0x80808080ull}, {0x03, 0}, {0x05, xyz(x0, y0, z)}, {0x03, static_cast<std::uint64_t>((x1 - x0) * 16) | static_cast<std::uint64_t>((y1 - y0) * 16) << 16}, {0x05, xyz(x1, y1, z)}});
}
constexpr std::uint64_t kAlways = 1ull << 16 | 1ull << 17, kGequal = 1ull << 16 | 2ull << 17;
void setup(Packet &p) {
    p.regs({{0x1A, 1}, {0x18, 0}, {0x40, 255ull << 16 | 255ull << 48}, {0x4C, 4ull << 16}, {0x4E, kZ}, {0x3B, 0}, {0x14, 0}});  // ZBUF PSMZ32
}
void ask(Packet &p, int x, int y, int w, int h) {
    p.regs({{0x50, kZ * 32 | 4ull << 16 | 0x30ull << 24}, {0x51, static_cast<std::uint64_t>(x) | static_cast<std::uint64_t>(y) << 16}, {0x52, static_cast<std::uint64_t>(w) | static_cast<std::uint64_t>(h) << 32}, {0x53, 1}});
}
void texture(Packet &p) {  // 8x8, ajedrez de alfa 0 y 128
    p.regs({{0x50, kTexture << 32 | 1ull << 48}, {0x51, 0}, {0x52, 8ull | 8ull << 32}, {0x53, 0}});
    std::vector<std::uint32_t> t(64);
    for (int i = 0; i < 64; ++i) t[static_cast<std::size_t>(i)] = ((i ^ i / 8) & 1) ? 0x80FFFFFFu : 0x00FFFFFFu;
    p.image(t);
}
// ATE, ATST = GEQUAL, AREF = 128, AFAIL = KEEP; TEX0 con TCC y TFX = DECAL
constexpr std::uint64_t kHoles = kGequal | 1 | 5ull << 1 | 128ull << 4;
void bind(Packet &p) { p.regs({{0x06, kTexture | 1ull << 14 | 3ull << 26 | 3ull << 30 | 1ull << 34 | 1ull << 35}}); }
constexpr std::uint64_t kTextured = 6 | 1 << 4 | 1 << 8;
}

int main(int argc, char **argv) {
    const bool negative = argc > 1 && !std::strcmp(argv[1], "--inyectar");
    DepthHle d(negative);
    d.begin(coregs::RegisterFile{});
    std::vector<std::uint32_t> out(64);
    const auto read = [&] { return d.answer(out.data(), out.size() * 4); };
    Packet p;
    check(read() == coregs::hle::kNoRequest, "sin peticion no hay respuesta");

    setup(p), sprite(p, kGequal, 0, 0, 32, 32, 900), ask(p, 8, 8, 8, 8), p.to(d);
    check(read() & coregs::hle::kNoClear, "sin borrado a la vista no se contesta");

    sprite(p, kAlways, 0, 0, 256, 256, 100), sprite(p, kGequal, 12, 0, 32, 32, 500), sprite(p, kGequal, 0, 0, 32, 32, 50), ask(p, 8, 8, 8, 8), p.to(d);
    bool ok = read() == 0;
    for (std::size_t i = 0; i < 64; ++i) ok &= out[i] == (i % 8 >= 4 ? 500u : 100u);
    check(ok, "borrado, algo delante y algo detras");

    sprite(p, kAlways, 0, 0, 256, 256, 100), bind(p), sprite(p, kHoles, 8, 8, 16, 16, 700, kTextured), ask(p, 8, 8, 8, 8), p.to(d);
    check(read() & coregs::hle::kDrawnTexture, "una textura que no se ha visto subir no se da por buena");

    texture(p), sprite(p, kAlways, 0, 0, 256, 256, 100), bind(p), sprite(p, kHoles, 8, 8, 16, 16, 700, kTextured), ask(p, 8, 8, 8, 8), p.to(d);
    ok = read() == 0;
    for (std::size_t i = 0; i < 64; ++i) ok &= out[i] == (((i ^ i / 8) & 1) ? 700u : 100u);
    check(ok, "los huecos de una textura dejan ver lo de detras");

    // Borrado de 24 bits y lectura de 32: el byte alto es lo que hubiera, y solo se sabe si se ha visto subir.
    p.regs({{0x4E, kZ | 1ull << 24}}), sprite(p, kAlways, 0, 0, 256, 256, 100), ask(p, 8, 8, 8, 8), p.to(d);
    check(read() & coregs::hle::kHighByte, "el byte alto que no se conoce no se inventa");
    p.regs({{0x50, (kZ * 32) << 32 | 4ull << 48 | 0x1Bull << 56}, {0x51, 0}, {0x52, 64ull | 32ull << 32}, {0x53, 0}}), p.image(std::vector<std::uint32_t>(512, 0xABABABABu));
    sprite(p, kAlways, 0, 0, 256, 256, 100), ask(p, 8, 8, 8, 8), p.to(d);
    ok = read() == 0;
    for (const auto v : out) ok &= v == 0xAB000064u;
    check(ok, "con su textura subida, el byte alto es el suyo");
    p.regs({{0x4E, kZ}});

    // Un juego que nunca lee: lo guardado tiene tope, y despues se sigue contestando bien.
    for (int i = 0; i < 60000; ++i) sprite(p, i & 1 ? kAlways : kGequal, 0, 0, 32, 32, static_cast<std::uint32_t>(i)), p.to(d);
    check(d.stats().forgotten > 0 && d.stats().peak_bytes <= 65u << 20 && d.stats().peak_steps <= 20001, "la memoria esta acotada");
    sprite(p, kAlways, 0, 0, 256, 256, 7), ask(p, 8, 8, 8, 8), p.to(d);
    ok = read() == 0;
    for (const auto v : out) ok &= v == 7u;
    check(ok, "despues de olvidar se vuelve a contestar");
    std::printf("%d de %d; pasos como mucho %llu, %.1f MB, olvidos %llu\n", done - bad, done, static_cast<unsigned long long>(d.stats().peak_steps), static_cast<double>(d.stats().peak_bytes) / 1048576, static_cast<unsigned long long>(d.stats().forgotten));
    if (negative) return bad == 1 ? 0 : 1;  // sin mirar los huecos, solo puede fallar el suyo
    return bad ? 1 : 0;
}
