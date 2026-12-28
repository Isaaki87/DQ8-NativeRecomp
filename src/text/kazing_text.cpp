// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "text/kazing_text.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>

namespace alchemy::text {
namespace {

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
constexpr std::uint8_t kCharisSil[] = {
#embed "CharisSIL-Regular.ttf"
};
#pragma clang diagnostic pop

// Lo que hay en cada celda, desde la 1. Los cinco idiomas comparten la hoja.
constexpr char32_t kLetters[] =
    U"!#$%&'()*+,-./0123456789:;<=>?ABCDEFGHIJKLMNOPQRSTUVWXYZ[]_abcdefghijklmnopqrstuvwxyz{}\u0152\u2014\u0153\u00A1"
    U"\u00AB\u00B0\u00B1\u2018\u00BB\u00BF\u00C0\u00C1\u00C2\u00C4\u00C7\u00C8\u00C9\u00CA\u00CB\u00CC\u00CD\u00CE\u00CF\u00D1\u00D2\u00D3\u00D4"
    U"\u00D6\u00D9\u00DA\u00DB\u00DC\u00DF\u00E0\u00E1\u00E2\u00E4\u00E7\u00E8\u00E9\u00EA\u00EB\u00EC\u00ED\u00EE\u00EF\u00F1\u00F2\u00F3\u00F4"
    U"\u00F6\u00F9\u00FA\u00FB\u00FC\"\u201E\u201C\u2019\u2018\u2013\u2014\u2190\u2192\u2191\u2193\u21D4\u21D2\u2606\u2605\u203B~\u266A"
    U"\u266B\u25CB\u25CF\u25B3\u25B2\u25BD\u25BC\u25A1\u25A0\u00AE\u2122-\u201D\u00D5\u00F5";
static_assert(std::size(kLetters) == KazingText::kCodes);  // la 0 no tiene letra y el cero final ocupa su sitio

bool digit(char32_t c) { return c >= '0' && c <= '9'; }
bool upper(char32_t c) { return (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE) || c == 0x152; }
bool lower(char32_t c) { return (c >= 'a' && c <= 'z') || (c >= 0xDF && c <= 0xFF) || c == 0x153; }

// El borde del dibujo, con la fracción que da el suavizado del primer y del último píxel.
std::optional<Box> ink_box(const std::vector<float> &ink, int code) {
    const int left = code % KazingText::kColumns * KazingText::kCellWidth, top = code / KazingText::kColumns * KazingText::kCellHeight;
    std::array<float, KazingText::kCellWidth> column{};
    std::array<float, KazingText::kCellHeight> row{};
    for (int y = 0; y < KazingText::kCellHeight; ++y)
        for (int x = 0; x < KazingText::kCellWidth; ++x) {
            const float v = ink[static_cast<std::size_t>((top + y) * 512 + left + x)];
            column[static_cast<std::size_t>(x)] = std::max(column[static_cast<std::size_t>(x)], v), row[static_cast<std::size_t>(y)] = std::max(row[static_cast<std::size_t>(y)], v);
        }
    const auto ends = [](const auto &line, float &from, float &to) {
        const auto some = [](float v) { return v > 0; };
        const auto a = std::find_if(line.begin(), line.end(), some);
        if (a == line.end()) return false;
        const auto b = std::find_if(line.rbegin(), line.rend(), some);
        from = static_cast<float>(a - line.begin()) + 1 - *a, to = static_cast<float>(line.rend() - b) - 1 + *b;
        if (to <= from) {  // un solo trazo, más fino que un píxel
            const float middle = (from + to) / 2, half = std::max(*a, *b) / 2;
            from = middle - half, to = middle + half;
        }
        return true;
    };
    Box b;
    if (!ends(column, b.x0, b.x1) || !ends(row, b.y0, b.y1)) return std::nullopt;
    return b;
}

}

char32_t KazingText::letter(int code) { return code > 0 && code < kCodes ? kLetters[code - 1] : 0; }

KazingText::KazingText() : KazingText(kCharisSil) {}
KazingText::KazingText(std::span<const std::uint8_t> font) : font_(font) {}

// La hoja se reconoce por cómo es, no por una huella: vale para las dos que trae el juego y para cualquier dato que las retoque.
// Las letras con tilde llevan debajo la misma letra sin ella, y las celdas 1 a 175 tienen dibujo. Nada que no sea la fuente cumple eso.
bool KazingText::known(const Sheet &s) const {
    for (int code = 1; code < kCodes; ++code) if (!ink_box(s.ink, code)) return false;
    const auto code_of = [](char32_t c) { return static_cast<int>(std::find(std::begin(kLetters), std::end(kLetters), c) - std::begin(kLetters)) + 1; };
    const auto same = [&](char32_t a, char32_t b, int from, int to) {  // mitad de abajo, con un píxel de holgura
        const int ca = code_of(a), cb = code_of(b);
        float best = 1e9f, total = 0;
        for (int shift = -2; shift <= 2; ++shift) {
            float diff = 0;
            total = 0;
            for (int y = from; y < to; ++y)
                for (int x = 2; x < kCellWidth - 2; ++x) {
                    const float va = s.ink[static_cast<std::size_t>((ca / kColumns * kCellHeight + y) * 512 + ca % kColumns * kCellWidth + x)];
                    const float vb = s.ink[static_cast<std::size_t>((cb / kColumns * kCellHeight + y) * 512 + cb % kColumns * kCellWidth + x + shift)];
                    diff += std::abs(va - vb), total += va + vb;
                }
            best = std::min(best, diff);
        }
        return total > 0 && best < total * 0.25f;
    };
    const Box H = *ink_box(s.ink, code_of('H'));
    const int bottom = static_cast<int>(std::lround(H.y1)), middle = static_cast<int>(std::lround((H.y0 + H.y1) / 2));
    return bottom - middle >= 5 && bottom <= kCellHeight && same('E', 0xC9, middle, bottom) && same('O', 0xD6, middle, bottom) && same('u', 0xFC, middle, bottom) && same('a', 0xE0, middle, bottom) && same('n', 0xF1, middle, bottom);
}

int KazingText::sheet(const std::uint8_t *texels, const std::uint32_t palette[16]) {
    if (!font_.valid()) return -1;
    Sheet s;
    s.ink.resize(512 * 256);
    std::array<float, 16> level;
    for (std::size_t i = 0; i < 16; ++i) {
        level[i] = static_cast<float>(palette[i] >> 24) / 128.0f;
        if (level[i] > 1.0f || (level[i] > 0 && (palette[i] & 0xFFFFFF) != 0xFFFFFF)) return -1;  // el color lo ponen los vértices
    }
    for (std::size_t i = 0; i < s.ink.size(); ++i) s.ink[i] = level[texels[i] & 15];
    if (!known(s)) return -1;
    fit(s);
    sheets_.push_back(std::move(s));
    return static_cast<int>(sheets_.size()) - 1;
}

int KazingText::cell(int sheet, float u0, float v0, float u1, float v1, float rect[4], float ink[4]) {
    if (sheet < 0 || static_cast<std::size_t>(sheet) >= sheets_.size()) return -1;
    const int column = static_cast<int>(std::lround(u0 / kCellWidth)), row = static_cast<int>(std::lround(v0 / kCellHeight)), code = row * kColumns + column;
    const float left = static_cast<float>(column * kCellWidth), top = static_cast<float>(row * kCellHeight);
    if (column >= kColumns || code <= 0 || code >= kCodes) return -1;
    if (std::abs(u0 - left) > 1.5f || std::abs(v0 - top) > 1.5f || std::abs(u1 - left - kCellWidth) > 1.5f || std::abs(v1 - top - kCellHeight) > 1.5f) return -1;
    rect[0] = left, rect[1] = top, rect[2] = left + kCellWidth, rect[3] = top + kCellHeight;
    const Box &b = sheets_[static_cast<std::size_t>(sheet)].shapes[static_cast<std::size_t>(code)].ink;
    ink[0] = left + b.x0, ink[1] = top + b.y0, ink[2] = left + b.x1, ink[3] = top + b.y1;
    return code;
}

void KazingText::fit(Sheet &s) {
    std::array<std::optional<Box>, kCodes> ink;
    std::array<Outline, kCodes> outline;
    std::array<Box, kCodes> font;
    for (int i = 1; i < kCodes; ++i) {
        const auto k = static_cast<std::size_t>(i);
        ink[k] = ink_box(s.ink, i), outline[k] = font_.glyph(letter(i)), font[k] = outline[k].box();
    }
    // Las alturas comunes, de varias letras cada una: así todas se apoyan en la misma línea aunque el original baile un píxel.
    const auto mean = [&](std::u32string_view from, auto &&side) {
        float in_cell = 0, in_font = 0;
        for (const char32_t c : from) {
            const auto k = static_cast<std::size_t>(std::find(std::begin(kLetters), std::end(kLetters), c) - std::begin(kLetters)) + 1;
            in_cell += side(*ink[k], true), in_font += side(font[k], false);
        }
        return Point{in_font / static_cast<float>(from.size()), in_cell / static_cast<float>(from.size())};
    };
    const auto high = [](const Box &b, bool cell) { return cell ? b.y0 : b.y1; };
    const auto low = [](const Box &b, bool cell) { return cell ? b.y1 : b.y0; };
    const Point base = mean(U"HIEFTAMNrfhkmnix", low), cap = mean(U"HIEFTLBDPR", high), small = mean(U"xuvwyz", high), tail = mean(U"pq", low), tall = mean(U"bdhkl", high);
    const float global_y = (base.y - cap.y) / (cap.x - base.x);
    float global_x = 0;
    int letters = 0;
    for (int i = 1; i < kCodes; ++i)
        if (const auto k = static_cast<std::size_t>(i); (upper(letter(i)) || lower(letter(i))) && ink[k]->x1 - ink[k]->x0 >= 7) global_x += (ink[k]->x1 - ink[k]->x0) / (font[k].x1 - font[k].x0), ++letters;
    global_x /= static_cast<float>(std::max(letters, 1));
    for (int i = 1; i < kCodes; ++i) {
        const auto k = static_cast<std::size_t>(i);
        Shape &g = s.shapes[k];
        g.blank = !ink[k];
        if (ink[k]) g.ink = *ink[k];
        if (g.blank || outline[k].empty()) continue;
        const char32_t c = letter(i);
        const Box &from = font[k], &to = *ink[k];
        g.outline = std::move(outline[k]);
        const float wide = to.x1 - to.x0;
        const float scale = wide / (from.x1 - from.x0);
        const bool word = upper(c) || lower(c) || digit(c);
        g.scale_x = wide < 7 ? global_x : word ? std::clamp(scale, global_x * 0.85f, global_x * 1.18f) : scale;
        g.x = (to.x0 + to.x1) / 2 - (from.x0 + from.x1) / 2 * g.scale_x;
        const auto knot = [&](float f, float y) { g.font[static_cast<std::size_t>(g.knots)] = f, g.cell[static_cast<std::size_t>(g.knots++)] = y; };
        if (lower(c)) knot(tail.x, tail.y), knot(base.x, base.y), knot(small.x, small.y), knot(tall.x, tall.y);
        else if (word) knot(base.x, base.y), knot(cap.x, cap.y);
        else if (to.y1 - to.y0 >= 7) knot(from.y0, to.y1), knot(from.y1, to.y0);
        else {
            const float middle = (from.y0 + from.y1) / 2, at = (to.y0 + to.y1) / 2;
            knot(middle - 100, at + 100 * global_y), knot(middle + 100, at - 100 * global_y);
        }
        // Una tilde que se saldría de la celda se baja con las demás: el juego las aprieta contra la letra.
        if (upper(c) && from.y1 > cap.x * 1.08f) knot(from.y1, to.y0);
    }
    // El grosor: tanta tinta como en el original, en las minúsculas.
    float want = 0;
    const auto a = static_cast<int>(std::find(std::begin(kLetters), std::end(kLetters), U'a') - std::begin(kLetters)) + 1;
    for (int code = a; code < a + 26; ++code)
        for (int y = 0; y < kCellHeight; ++y)
            for (int x = 0; x < kCellWidth; ++x) want += s.ink[static_cast<std::size_t>((code / kColumns * kCellHeight + y) * 512 + code % kColumns * kCellWidth + x)];
    float low_bold = 0, high_bold = 1.5f;
    for (int step = 0; step < 6; ++step) {
        const float bold = (low_bold + high_bold) / 2;
        float have = 0;
        for (int code = a; code < a + 26; ++code) for (const std::uint8_t v : draw(s, code, kCellWidth * 2, kCellHeight * 2, bold).bytes) have += static_cast<float>(v) / (255.0f * 4);
        (have < want ? low_bold : high_bold) = bold;
    }
    s.bold = (low_bold + high_bold) / 2;
}

KazingText::Drawn KazingText::draw(const Sheet &s, int code, int width, int height, float bold) const {
    const Shape &g = s.shapes[static_cast<std::size_t>(code)];
    Drawn d;
    if (g.blank) return d;
    const float sx = static_cast<float>(width) / kCellWidth, sy = static_cast<float>(height) / kCellHeight;
    if (g.outline.empty()) {  // la fuente no la tiene: el dibujo del juego, ampliado con una curva y con el borde afilado
        const int left = code % kColumns * kCellWidth, top = code / kColumns * kCellHeight;
        const auto at = [&](int x, int y) { return x < 0 || y < 0 || x >= kCellWidth || y >= kCellHeight ? 0.0f : s.ink[static_cast<std::size_t>((top + y) * 512 + left + x)]; };
        const auto weight = [](float t) { t = std::abs(t); return t < 1 ? (4 - 6 * t * t + 3 * t * t * t) / 6 : t < 2 ? (2 - t) * (2 - t) * (2 - t) / 6 : 0.0f; };
        d.width = width, d.height = height, d.bytes.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) {
                const float u = (static_cast<float>(x) + 0.5f) / sx - 0.5f, v = (static_cast<float>(y) + 0.5f) / sy - 0.5f;
                const int iu = static_cast<int>(std::floor(u)), iv = static_cast<int>(std::floor(v));
                float sum = 0;
                for (int j = -1; j <= 2; ++j) for (int i = -1; i <= 2; ++i) sum += at(iu + i, iv + j) * weight(u - static_cast<float>(iu + i)) * weight(v - static_cast<float>(iv + j));
                const float sharp = std::max(1.0f, std::min(sx, sy) * 0.8f);
                d.bytes[static_cast<std::size_t>(y * width + x)] = static_cast<std::uint8_t>(std::lround(std::clamp((sum - 0.42f) * sharp + 0.5f, 0.0f, 1.0f) * 255));
            }
        return d;
    }
    const float grow = bold * std::min(sx, sy);
    const auto place = [&](Point p) {
        int i = 0;
        while (i + 2 < g.knots && p.y > g.font[static_cast<std::size_t>(i + 1)]) ++i;
        const auto a = static_cast<std::size_t>(i), b = a + 1;
        const float y = g.cell[a] + (p.y - g.font[a]) * (g.cell[b] - g.cell[a]) / (g.font[b] - g.font[a]);
        return Point{(p.x * g.scale_x + g.x) * sx, y * sy};
    };
    Box b{1e9f, 1e9f, -1e9f, -1e9f};
    for (const auto &c : g.outline.contours)
        for (const Point p : c) {
            const Point q = place(p);
            b = {std::min(b.x0, q.x), std::min(b.y0, q.y), std::max(b.x1, q.x), std::max(b.y1, q.y)};
        }
    d.x = static_cast<int>(std::floor(b.x0 - grow)), d.y = static_cast<int>(std::floor(b.y0 - grow));
    d.width = static_cast<int>(std::ceil(b.x1 + grow)) - d.x, d.height = static_cast<int>(std::ceil(b.y1 + grow)) - d.y;
    d.bytes = text::cover(g.outline, [&](Point p) { const Point q = place(p); return Point{q.x - static_cast<float>(d.x), q.y - static_cast<float>(d.y)}; }, d.width, d.height, grow, grow * 0.5f);
    return d;
}

// Lo que va debajo de una letra (sombra, halo, contorno) son copias suyas corridas uno o dos píxeles: nítidas harían escalones.
void KazingText::soften(Drawn &d, float radius) {
    const int r = static_cast<int>(std::ceil(radius));
    if (d.bytes.empty() || r < 1) return;
    std::vector<float> weight;
    float all = 0;
    for (int i = -r; i <= r; ++i) weight.push_back(std::max(0.0f, radius + 0.5f - std::abs(static_cast<float>(i)))), all += weight.back();
    const int width = d.width + 2 * r, height = d.height + 2 * r;
    std::vector<float> rows(static_cast<std::size_t>(width * d.height)), out(static_cast<std::size_t>(width * height));
    for (int y = 0; y < d.height; ++y)
        for (int x = 0; x < d.width; ++x)
            for (int i = 0; i <= 2 * r; ++i) rows[static_cast<std::size_t>(y * width + x + i)] += static_cast<float>(d.bytes[static_cast<std::size_t>(y * d.width + x)]) * weight[static_cast<std::size_t>(i)] / all;
    for (int y = 0; y < d.height; ++y)
        for (int i = 0; i <= 2 * r; ++i)
            for (int x = 0; x < width; ++x) out[static_cast<std::size_t>((y + i) * width + x)] += rows[static_cast<std::size_t>(y * width + x)] * weight[static_cast<std::size_t>(i)] / all;
    d.x -= r, d.y -= r, d.width = width, d.height = height, d.bytes.resize(out.size());
    std::transform(out.begin(), out.end(), d.bytes.begin(), [](float v) { return static_cast<std::uint8_t>(std::lround(std::min(v, 255.0f))); });
}

coregs::SpriteOverlay::Cover KazingText::cover(int sheet, int cell, int width, int height, bool under) {
    if (sheet < 0 || static_cast<std::size_t>(sheet) >= sheets_.size() || cell <= 0 || cell >= kCodes || width < 1 || height < 1) return {};
    auto it = cache_.find({sheet, cell, width, height, under});
    if (it == cache_.end()) {
        if (bytes_ > 16u << 20) cache_.clear(), bytes_ = 0;  // al cambiar mucho de tamaño la ventana
        const Sheet &s = sheets_[static_cast<std::size_t>(sheet)];
        Drawn drawn = draw(s, cell, width, height, s.bold);
        if (under) soften(drawn, 0.6f * std::min(static_cast<float>(width) / kCellWidth, static_cast<float>(height) / kCellHeight));
        it = cache_.emplace(std::array{sheet, cell, width, height, static_cast<int>(under)}, std::move(drawn)).first;
        bytes_ += it->second.bytes.size();
    }
    const Drawn &d = it->second;
    return {d.bytes.empty() ? nullptr : d.bytes.data(), d.x, d.y, d.width, d.height};
}

}
