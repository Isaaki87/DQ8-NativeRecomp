// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Alchemy Cadence: qué escena dibuja la imagen anterior sobre la nueva (OOMPH F4). Paquetes inventados, sin datos del juego.
#include "cadence/intermediate.hpp"

#include <cstdio>

namespace cadence = alchemy::cadence;
using cadence::Scene;
using Words = std::vector<std::uint32_t>;

static int failures = 0;
static void check(bool ok, const char *what) { ok ? 0 : (++failures, std::printf("MAL: %s\n", what)); }

// Una etiqueta GIF en modo A+D y sus registros.
static void registers(Words &w, std::initializer_list<std::pair<std::uint32_t, std::uint32_t>> list) {
    w.insert(w.end(), {static_cast<std::uint32_t>(list.size()) | 0x8000u, 1u << 28, 0xEu, 0u});
    for (const auto &[reg, value] : list) w.insert(w.end(), {value, 0u, reg, 0u});
}
static void direct(Scene &s, const Words &gif) {
    s.words.push_back(0x50u << 24 | static_cast<std::uint32_t>(gif.size() / 4));
    while (s.words.size() % 4) s.words.insert(s.words.begin(), 0u);  // DIRECT acaba en múltiplo de 128 bits
    s.words.insert(s.words.end(), gif.begin(), gif.end());
}

int main() {
    // Búferes en las páginas 0 y 70, de 640 de ancho. TEX0 mide la base en bloques: 32 por página.
    const std::uint32_t frame_a = 0u | 10u << 16, frame_b = 70u | 10u << 16, tex_a = 0u | 10u << 14, tex_b = 70u * 32 | 10u << 14, palette = 0x13u << 20;
    Words out, read, gif;
    registers(gif, {{0x4C, frame_b}, {6, tex_a}});
    cadence::frame_targets(gif.data(), static_cast<std::uint32_t>(gif.size()), out, read);
    check(out == Words{tex_b} && read == Words{tex_a}, "destino y textura en las mismas unidades");

    const auto feeds = [&](std::initializer_list<std::pair<std::uint32_t, std::uint32_t>> list) {
        Scene s;
        Words w;
        registers(w, list), direct(s, w), s.parse();
        return s.feeds({tex_a}, {tex_b});  // se ve A y se dibuja en B
    };
    const std::uint32_t textured = 6 | 16, plain = 6;
    check(feeds({{0x4C, frame_b}, {6, tex_a}, {0, textured}, {5, 0}, {5, 0}}), "la imagen que se ve, dibujada en la nueva");
    check(feeds({{6, tex_a}, {0, textured}, {5, 0}}), "el destino lo puso otro camino");
    check(!feeds({{0x4C, frame_b}, {6, tex_b}, {0, textured}, {5, 0}}), "lee la que se está haciendo, no la anterior");
    check(!feeds({{0x4C, frame_a}, {6, tex_a}, {0, textured}, {5, 0}}), "dibuja en la que se ve");
    check(!feeds({{0x4C, frame_b}, {6, tex_a | palette}, {0, textured}, {5, 0}}), "textura de paleta guardada en los 8 bits altos");
    check(!feeds({{0x4C, frame_b}, {6, tex_a}, {0, plain}, {5, 0}}), "sin textura");
    check(!feeds({{0x4C, frame_b}, {6, tex_a}, {0, textured}}), "sin vértices");
    check(!feeds({{0x4D, frame_b}, {6, tex_b}, {7, tex_a}, {0x4C, frame_b}, {0, textured}, {5, 0}}), "el otro contexto");
    check(feeds({{0x4D, frame_b}, {7, tex_a}, {0, textured | 1u << 9}, {5, 0}}), "el segundo contexto");

    Scene s;  // un paquete partido entre dos envíos
    Words w;
    registers(w, {{0x4C, frame_b}, {6, tex_a}, {0, textured}, {5, 0}});
    direct(s, Words(w.begin(), w.begin() + 12));
    Words rest(w.begin() + 12, w.end());
    while (s.words.size() % 4 != 3) s.words.push_back(0u);
    s.words.push_back(0x50u << 24 | static_cast<std::uint32_t>(rest.size() / 4));
    s.words.insert(s.words.end(), rest.begin(), rest.end());
    s.parse();
    check(s.feeds({tex_a}, {tex_b}), "un paquete partido en dos envíos");
    std::printf("realimentacion: %d fallos\n", failures);
    return failures != 0;
}
