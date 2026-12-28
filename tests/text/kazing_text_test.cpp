// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Kazing Text sin GPU ni datos del juego: la fuente incluida, el reconocimiento de la hoja con una sintetica, y lo que las letras
// apartadas hacen cuando el juego dibuja encima, las copia o las lee (core2_held_sprites.hpp).
//   kazing_text_test [--inyectar]     --inyectar pide una letra que no existe: la prueba tiene que notarlo
#include "core2/core2_held_sprites.hpp"
#include "text/kazing_text.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>

using namespace alchemy::text;
using namespace coregs;
using namespace coregs::core2;

namespace {

int failures = 0, checks = 0;
void check(bool ok, const char *what) {
    ++checks;
    if (!ok) ++failures, std::printf("FALLA %s\n", what);
}

// Una hoja como las del juego, dibujada con la propia fuente: 23 columnas de 22 x 26, cuatro bits por texel.
std::vector<std::uint8_t> sheet_of(const OutlineFont &font) {
    std::vector<std::uint8_t> out(512 * 256);
    const float k = 15.0f / font.glyph('H').box().y1, base = 20;
    for (int code = 1; code < KazingText::kCodes; ++code) {
        const Outline o = font.glyph(KazingText::letter(code));
        std::vector<std::uint8_t> pixels(22 * 26);
        if (o.empty()) for (int y = 8; y < 16; ++y) for (int x = 6; x < 16; ++x) pixels[static_cast<std::size_t>(y * 22 + x)] = 255;
        else {
            const Box b = o.box();
            const float kx = std::min(k * 0.75f, 20.0f / (b.x1 - b.x0));
            // Las tildes altas se aprietan, como hace el juego.
            const float ky = std::min(k, 19.5f / std::max(b.y1, 1.0f));
            pixels = cover(o, [&](Point p) { return Point{11 + (p.x - (b.x0 + b.x1) / 2) * kx, base - (p.y > 0 ? p.y * (p.y > font.glyph('H').box().y1 ? ky : k) : p.y * k)}; }, 22, 26, 0, 0);
        }
        for (int y = 0; y < 26; ++y)
            for (int x = 0; x < 22; ++x) out[static_cast<std::size_t>((code / 23 * 26 + y) * 512 + code % 23 * 22 + x)] = static_cast<std::uint8_t>(pixels[static_cast<std::size_t>(y * 22 + x)] * 15 / 255);
    }
    return out;
}

void font_and_sheet(const std::vector<std::uint8_t> &file, bool inject) {
    const OutlineFont font(file);
    check(font.valid(), "la fuente se lee");
    // Lo que escriben los cinco idiomas de la edicion PAL.
    std::u32string text = U"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.,;:!?'\"()-/%&+*"
                          U"ÀÁÂÄÇÈÉÊËÌÍÎÏÑÒÓÔÖÙÚÛÜßàáâäçèéêëìíîïñòóôöùúûü¡¿ŒœÕõ«»°„“”‘’–—";
    if (inject) text += U'\u4E00';
    for (const char32_t c : text) {
        check(!font.glyph(c).empty(), "la fuente tiene todas las letras de los cinco idiomas");
        bool found = false;
        for (int code = 1; code < KazingText::kCodes; ++code) found |= KazingText::letter(code) == c;
        check(found, "la hoja del juego tiene esa letra");
    }
    check(font.glyph(U'\u4E00').empty(), "una letra que falta sale vacia");
    check(!OutlineFont(std::span<const std::uint8_t>{}).valid(), "un fichero vacio no es una fuente");
    check(!OutlineFont(std::span(file).first(200)).valid() || OutlineFont(std::span(file).first(200)).glyph('A').empty(), "un fichero cortado no da letras");

    std::uint32_t palette[16], tinted[16];
    for (std::uint32_t i = 0; i < 16; ++i) palette[i] = (i * 128 / 15) << 24 | 0xFFFFFF, tinted[i] = (i * 128 / 15) << 24 | 0x2040FF;
    const auto texels = sheet_of(font);
    KazingText t;
    std::vector<std::uint8_t> noise(texels.size());
    std::mt19937 rng(9);
    for (auto &v : noise) v = static_cast<std::uint8_t>(rng() & 15);
    check(t.sheet(noise.data(), palette) < 0, "una textura cualquiera no es una hoja de letras");
    check(t.sheet(std::vector<std::uint8_t>(texels.size()).data(), palette) < 0, "una vacia tampoco");
    check(t.sheet(texels.data(), tinted) < 0, "ni una con color propio");
    const int s = t.sheet(texels.data(), palette);
    check(s == 0, "la hoja se reconoce");
    if (s < 0) return;
    float rect[4], ink[4];
    const auto cell = [&](int code, float grow) {
        const float u = static_cast<float>(code % 23 * 22), v = static_cast<float>(code / 23 * 26);
        return t.cell(s, u, v, u + 22 + grow, v + 26 + grow, rect, ink);
    };
    for (int code = 1; code < KazingText::kCodes; ++code) check(cell(code, code & 1 ? 1.0f : 0.0f) == code, "cada celda es su letra");
    check(cell(0, 0) < 0 && t.cell(s, 5, 0, 27, 26, rect, ink) < 0 && t.cell(s, 22, 0, 66, 26, rect, ink) < 0, "un trozo que no es una celda se deja al juego");
    // La letra no se mueve ni cambia de tamano: su tinta cae donde la del original, a cualquier resolucion.
    for (const int scale : {1, 2, 5, 9})
        for (const char32_t c : std::u32string(U"HaegpÑüß¿8")) {
            int code = 1;
            while (KazingText::letter(code) != c) ++code;
            cell(code, 0);
            const auto d = t.cover(s, code, 22 * scale, 26 * scale, false);
            int top = 1 << 20, low = -1;
            for (int y = 0; y < d.height; ++y) for (int x = 0; x < d.width; ++x) if (d.bytes[y * d.width + x] > 96) top = std::min(top, y + d.y), low = std::max(low, y + d.y + 1);
            const float limit = 1.0f + 1.0f / static_cast<float>(scale);
            check(low > 0 && std::abs(static_cast<float>(top) / static_cast<float>(scale) - (ink[1] - rect[1])) <= limit && std::abs(static_cast<float>(low) / static_cast<float>(scale) - (ink[3] - rect[1])) <= limit,
                  "la letra ocupa la altura de la original");
        }
    const std::size_t before = t.cached_bytes();
    t.cover(s, 40, 44, 52, false);
    const std::size_t once = t.cached_bytes();
    t.cover(s, 40, 44, 52, false);
    check(once >= before && t.cached_bytes() == once, "la segunda vez sale de la cache");
    for (int size = 22; size < 400; ++size) for (int code = 40; code < 60; ++code) t.cover(s, code, size, size, false);
    check(t.cached_bytes() <= (17u << 20), "la cache tiene un tope");
}

// ---- Lo que hace el juego despues de escribir las letras.
constexpr std::uint32_t kDrawn = 0, kShown = 0x70;
std::uint64_t frame_at(std::uint32_t fbp, std::uint32_t psm = 0) { return fbp | 8ull << 16 | static_cast<std::uint64_t>(psm) << 24; }

Batch quad(std::uint32_t fbp, PixelRect r, std::uint64_t prim, std::uint32_t psm = 0) {
    Batch b;
    b.cls = PrimClass::Sprite;
    b.state.effectivePrim = prim;
    b.state.ctx.frame = frame_at(fbp, psm);
    b.state.ctx.alpha = 0x44;
    b.state.ctx.test = 0x30000;
    b.state.ctx.scissor = 511ull << 16 | 447ull << 48;
    Vertex p, q;
    p.x4 = r.x0 * 16, p.y4 = r.y0 * 16, q.x4 = (r.x1 + 1) * 16, q.y4 = (r.y1 + 1) * 16;
    p.a = q.a = 128;
    b.vertices = {p, q};
    b.prims = {{PrimType::Sprite, 0, 2, r}};
    b.drawRect = r;
    return b;
}
Batch copy(std::uint32_t from, std::uint32_t to) {  // el bufer dibujado al que se ve
    Batch b = quad(to, {0, 0, 511, 447}, 1ull << primbit::kTme | 1ull << primbit::kFst, 1);
    b.state.ctx.tex0 = from * 32ull | 8ull << 14 | 9ull << 26 | 9ull << 30 | 1ull << 35;  // DECAL
    b.vertices[1].u = 512 * 16, b.vertices[1].v = 448 * 16;
    return b;
}

struct Table {
    HeldSprites held;
    std::vector<PixelRect> drawn;
    HeldSprites::Draw draw = [this](Batch &b, std::int32_t) { for (const auto &p : b.prims) drawn.push_back(p.rect); };
    // `from`: primera fila que deja ver la tijera.
    void letter(int x, int y, int from = 0) {
        HeldSprites::Sprite s;
        auto source = std::make_shared<HeldSprites::Source>();
        source->state = quad(kDrawn, {x, y, x + 21, y + 25}, 1ull << primbit::kTme | 1ull << primbit::kFst | 1ull << primbit::kAbe).state;
        s.source = source;
        s.corner[0].x4 = x * 16, s.corner[0].y4 = y * 16, s.corner[1].x4 = (x + 22) * 16, s.corner[1].y4 = (y + 26) * 16;
        s.corner[1].u = 22 * 16, s.corner[1].v = 26 * 16;
        s.texels = s.cut = {0, 0, 22, 26};
        s.rect = {x, y, x + 21, y + 25}, s.ink = {x + 4, y + 6, x + 16, y + 20};
        if (from > y) s.cut[1] = static_cast<float>(from - y), s.rect.y0 = from, s.ink.y0 = std::max(s.ink.y0, from);
        s.colour = {128, 128, 128}, s.alpha = 1, s.cell = 40;
        held.Hold(held.LayerOf(kDrawn, 8), s);
        held.Added(kDrawn, 8, draw);
    }
    void before(const Batch &b) { held.Before(b, draw); }
    std::size_t left(std::uint32_t fbp) const { const auto *l = held.Shown(fbp, 8); return l ? l->sprites.size() : 0; }
};

void after_the_letters() {
    { Table t; t.letter(100, 100); t.before(quad(kDrawn, {300, 300, 400, 400}, 0)); check(t.left(kDrawn) == 1 && t.drawn.empty(), "dibujar al lado no las toca"); }
    { Table t; t.letter(100, 100); t.before(quad(kDrawn, {50, 50, 300, 300}, 0)); check(t.left(kDrawn) == 0 && t.drawn.empty(), "una ventana opaca encima las borra"); }
    { Table t; t.letter(100, 100); t.before(quad(kDrawn, {110, 50, 300, 300}, 0)); check(t.left(kDrawn) == 0 && t.drawn.size() == 1, "si las tapa a medias, vuelve el dibujo del juego"); }
    { Table t; t.letter(100, 100); t.letter(130, 100); t.before(quad(kDrawn, {105, 110, 112, 116}, 0)); check(t.left(kDrawn) == 1 && t.drawn.size() == 1, "un cursor sobre una letra solo devuelve esa"); }
    { Table t; t.letter(100, 100); auto b = quad(kDrawn, {0, 0, 511, 447}, 1ull << primbit::kAbe); b.vertices[1].a = 64; t.before(b);
      check(t.left(kDrawn) == 1 && t.drawn.empty() && std::abs(t.held.Shown(kDrawn, 8)->sprites[0].colour[0] - 64) < 1, "un velo negro las oscurece igual"); }
    { Table t; t.letter(100, 100); t.before(copy(kDrawn, kShown)); check(t.left(kDrawn) == 1 && t.left(kShown) == 1 && t.drawn.empty(), "la copia al bufer visible se las lleva"); }
    { Table t; t.letter(100, 100); auto b = copy(kDrawn, 0x160); b.state.effectivePrim |= 1ull << primbit::kAbe; t.before(b); check(t.left(kDrawn) == 0 && t.drawn.size() == 1, "si el juego lee el bufer para otra cosa, encuentra sus letras"); }
    { Table t; t.letter(100, 100); t.held.ReturnBlocks(0, 32 * 64, t.draw); check(t.left(kDrawn) == 0 && t.drawn.size() == 1, "leer la memoria del GS tambien las devuelve"); }
    // Una linea que se desplaza deja letras de una sola fila. Se quedaban para siempre en el bufer visible.
    {
        Table t;
        for (int frame = 0; frame < 20; ++frame) {
            t.before(quad(kDrawn, {0, 0, 511, 447}, 0));
            t.letter(100, 100, 119);  // queda una fila de tinta, o dos
            t.letter(130, 100, 120);
            t.before(copy(kDrawn, kShown));
        }
        check(t.left(kDrawn) == 2 && t.left(kShown) == 2, "las letras recortadas a una fila no se acumulan");
    }
}

}

int main(int argc, char **argv) {
    const bool inject = argc > 2 && std::strcmp(argv[2], "--inyectar") == 0;
    std::ifstream in(argc > 1 ? argv[1] : "", std::ios::binary);
    const std::vector<std::uint8_t> file((std::istreambuf_iterator<char>(in)), {});
    font_and_sheet(file, inject);
    after_the_letters();
    std::printf("kazing_text: %d comprobaciones, %d fallos\n", checks, failures);
    return failures ? 1 : 0;
}
