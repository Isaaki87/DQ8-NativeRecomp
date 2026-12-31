// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Escribe un microprograma propio, sin datos del juego, que encadena dos senos y dos lecturas de P como hacen los juegos. Lo traduce vurecomp y lo
// comprueba vu1_efu_test.cpp.
#include "ps2/vu_ops.hpp"

#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    constexpr std::uint32_t kNop = 0x8000033Cu, kUpperNop = 0x000002FFu, kEnd = 0x40000000u, kVf1 = 1u << 11, kSine = 0x800007FCu;
    const auto field = [](unsigned f) { return f << 21; };
    const auto dest = [](unsigned lane) { return 8u >> lane << 21; };
    const auto mfp = [&](unsigned lane) { return 0x8000067Cu | dest(lane) | 2u << 16; };  // MFP.lane VF2, P
    std::vector<std::uint8_t> code(16384);
    std::uint32_t pc = 0;
    const auto put = [&](std::uint32_t lo, std::uint32_t hi = kUpperNop) { std::memcpy(&code[pc], &lo, 4), std::memcpy(&code[pc + 4], &hi, 4), pc += 8; };
    put(0x01E10000u);  // LQ.xyzw VF1, 0(VI0)
    for (int i = 0; i < 4; ++i) put(kNop);
    put(kSine | field(0) | kVf1);  // ESIN P, VF1x
    put(0x800007BFu);              // WAITP
    put(kSine | field(1) | kVf1);  // ESIN P, VF1y
    put(mfp(0));                   // aún el primero
    for (int i = 0; i < 26; ++i) put(kNop);
    put(mfp(1));                   // 28 ciclos después: todavía el primero
    put(mfp(2));                   // 29: ya el segundo
    put(kSine | field(2) | kVf1);  // ESIN P, VF1z
    put(kSine | field(3) | kVf1);  // espera a que acabe el anterior
    put(mfp(3));                   // el tercero
    for (int i = 0; i < 4; ++i) put(kNop);
    put(0x03E01001u);              // SQ.xyzw VF2, 1(VI0)
    put(kNop, kUpperNop | kEnd);
    put(kNop);
    const auto pcs = ps2::vu::reachable(code.data(), 16383u, 0u);
    char name[40];
    std::snprintf(name, sizeof name, "%016llX_0000.bin", static_cast<unsigned long long>(ps2::vu::program_key(code.data(), pcs, 0u)));
    std::ofstream(std::string(argv[1]) + "/" + name, std::ios::binary).write(reinterpret_cast<const char *>(code.data()), 16384);
}
