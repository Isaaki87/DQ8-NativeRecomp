// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Lo justo de TrueType para dibujar letras sueltas a cualquier tamaño: contornos y cobertura. Sin hinting, que a estos tamaños
// no aporta nada, y sin dependencias (docs/KAZING_TEXT.md explica por qué no FreeType).
#pragma once
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace alchemy::text {

struct Point { float x = 0, y = 0; };
struct Box { float x0 = 0, y0 = 0, x1 = 0, y1 = 0; };

struct Outline {  // contornos cerrados, ya en segmentos; y hacia arriba, en unidades de la fuente
    std::vector<std::vector<Point>> contours;
    bool empty() const { return contours.empty(); }
    Box box() const;
};

class OutlineFont {
public:
    explicit OutlineFont(std::span<const std::uint8_t> file);
    bool valid() const { return glyphs_ > 0; }
    Outline glyph(char32_t code) const;  // vacío si la fuente no la tiene
    float advance(char32_t code) const;  // lo que avanza la línea; 0 si no la tiene
    float em() const { return em_; }

private:
    std::span<const std::uint8_t> table(const char *tag) const;
    void add(Outline &out, unsigned glyph, const float m[6], int depth) const;
    unsigned index(char32_t code) const;  // 0: no está
    std::span<const std::uint8_t> file_, cmap_, loca_, glyf_, hmtx_;
    unsigned wide_ = 0;
    float em_ = 1;
    unsigned glyphs_ = 0;
    bool long_loca_ = false;
};

// Cobertura de 0 a 255 en una imagen de width x height, con la y hacia abajo. `bold_x` y `bold_y` ensanchan el trazo, en píxeles.
std::vector<std::uint8_t> cover(const Outline &outline, const std::function<Point(Point)> &place, int width, int height, float bold_x, float bold_y);

}
