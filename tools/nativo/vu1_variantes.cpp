// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Todos los programas VU1 que el juego puede pedir, sin haberlos visto jugando. Su microcódigo está en el ELF en piezas con la orden que las sube
// (MPG: posición y tamaño), así que basta con montar cada una sobre la pieza base y mirar qué se alcanza desde las entradas que usa el juego.
//   clang++ -std=gnu++20 -O1 -I external/ps2rt/runtime/include tools/nativo/vu1_variantes.cpp -o vu1_variantes.exe
//   vu1_variantes ELF CARPETA_DE_PROGRAMAS     añade a la carpeta los que falten; después, vu1_receta.py crear
#include "ps2/vu_ops.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>

using Bytes = std::vector<std::uint8_t>;
struct Piece { std::uint32_t to, bytes, from; };

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    std::ifstream in(argv[1], std::ios::binary);
    const Bytes elf((std::istreambuf_iterator<char>(in)), {});
    if (elf.size() < 0x29d400) return 1;
    std::vector<std::vector<Piece>> packs;
    for (std::uint32_t i = 0x28d000; i < 0x29d400;) {
        std::uint32_t w;
        std::memcpy(&w, &elf[i], 4);
        const std::uint32_t n = (w >> 16 & 255) ? w >> 16 & 255 : 256, at = w & 0xFFFF;
        if ((w >> 24 & 127) != 0x4A || at + n > 2048 || (i + 4) % 8) { i += 4; continue; }
        const Piece p{at * 8, n * 8, i + 4};
        const bool follows = !packs.empty() && packs.back().back().bytes == 2048 && packs.back().back().to + 2048 == p.to;
        if (follows || at * 8 == 0x640) packs.back().push_back(p);
        else packs.push_back({p});
        i += 4 + n * 8;
    }
    const std::filesystem::path folder = argv[2];
    std::set<std::uint32_t> entries;
    std::set<std::uint64_t> known;
    for (const auto &d : std::filesystem::directory_iterator(folder)) {
        const auto s = d.path().filename().string();
        known.insert(std::stoull(s.substr(0, 16), nullptr, 16)), entries.insert(static_cast<std::uint32_t>(std::stoul(s.substr(17, 4), nullptr, 16)));
    }
    int added = 0, seen = 0;
    for (const auto &pack : packs) {
        Bytes m(16384);
        for (const auto *p : std::initializer_list<const std::vector<Piece> *>{&packs[0], &pack}) for (const auto &x : *p) std::memcpy(&m[x.to], &elf[x.from], x.bytes);
        const auto inside = [&](std::uint32_t pc) { for (const auto &x : pack) if (pc >= x.to && pc < x.to + x.bytes) return true; return false; };
        std::set<std::uint32_t> before;  // lo alcanzado desde entradas anteriores: una que solo sea su continuación no es una entrada
        for (const std::uint32_t entry : entries) {
            if (!inside(entry)) continue;
            const auto pcs = ps2::vu::reachable(m.data(), 16383, entry);
            const bool closed = std::all_of(pcs.begin(), pcs.end(), [&](std::uint32_t pc) { return inside(pc) || pc < 0x2C0; });
            const std::uint64_t key = ps2::vu::program_key(m.data(), pcs, entry);
            const bool middle = entry > 0x960 && entry < 0x10E0 && before.count(entry);
            before.insert(pcs.begin(), pcs.end());
            if (known.count(key)) { ++seen; continue; }
            if (!closed || middle || pcs.size() < 3) continue;
            char name[32];
            std::snprintf(name, sizeof name, "%016llX_%04X.bin", static_cast<unsigned long long>(key), entry);
            std::ofstream(folder / name, std::ios::binary).write(reinterpret_cast<const char *>(m.data()), 16384);
            known.insert(key), ++added;
        }
    }
    std::printf("%zu paquetes; %d programas que ya estaban y %d nuevos\n", packs.size(), seen, added);
}
