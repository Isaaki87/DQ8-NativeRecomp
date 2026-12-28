// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Kazing Text: las letras del juego, con una fuente libre y a la resolución de salida (docs/KAZING_TEXT.md).
//
// AlchemyGS aparta los sprites que salen de una hoja de letras y pregunta aquí qué letra es cada uno y cómo se dibuja al tamaño con
// el que se va a ver. La lógica, el espaciado y los saltos de línea siguen siendo los del juego: solo cambia el dibujo.
#pragma once
#include "text/outline_font.hpp"

#include "coregs/overlay.h"

#include <array>
#include <map>
#include <vector>

namespace alchemy::text {

class KazingText final : public coregs::SpriteOverlay {
public:
    static constexpr int kColumns = 23, kCellWidth = 22, kCellHeight = 26, kCodes = 176;
    KazingText();
    explicit KazingText(std::span<const std::uint8_t> font);

    int sheet(const std::uint8_t *texels, const std::uint32_t palette[16]) override;
    int cell(int sheet, float u0, float v0, float u1, float v1, float rect[4], float ink[4]) override;
    Cover cover(int sheet, int cell, int width, int height, bool under) override;  // vale hasta la siguiente llamada

    std::size_t sheets() const { return sheets_.size(); }
    std::size_t cached_bytes() const { return bytes_; }
    static char32_t letter(int code);  // 0 si no hay

private:
    struct Shape {
        Outline outline;           // vacío: se amplía el dibujo del juego
        std::array<float, 8> font{}, cell{};  // la altura, a tramos: de la fuente a la celda
        int knots = 0;
        float scale_x = 1, x = 0;  // de la fuente a la celda
        Box ink;                   // lo dibujado, dentro de la celda
        bool blank = true;
    };
    struct Sheet {
        std::vector<float> ink;    // 512 x 256, de 0 a 1
        std::array<Shape, kCodes> shapes;
        float bold = 0;            // en píxeles de la celda
    };
    struct Drawn { std::vector<std::uint8_t> bytes; int x = 0, y = 0, width = 0, height = 0; };
    bool known(const Sheet &sheet) const;
    void fit(Sheet &sheet);
    static void soften(Drawn &d, float radius);
    Drawn draw(const Sheet &sheet, int code, int width, int height, float bold) const;

    OutlineFont font_;
    std::vector<Sheet> sheets_;
    std::map<std::array<int, 5>, Drawn> cache_;
    std::size_t bytes_ = 0;
};

}
