// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "text/outline_font.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace alchemy::text {
namespace {
using Bytes = std::span<const std::uint8_t>;
// Fuera del fichero, ceros: una fuente estropeada da letras vacías, no un fallo.
unsigned u8(Bytes b, std::size_t at) { return at < b.size() ? b[at] : 0u; }
unsigned u16(Bytes b, std::size_t at) { return u8(b, at) << 8 | u8(b, at + 1); }
int s16(Bytes b, std::size_t at) { return static_cast<std::int16_t>(u16(b, at)); }
std::uint32_t u32(Bytes b, std::size_t at) { return static_cast<std::uint32_t>(u16(b, at)) << 16 | u16(b, at + 2); }
Bytes part(Bytes b, std::size_t at, std::size_t size) { return at > b.size() ? Bytes{} : b.subspan(at, std::min(size, b.size() - at)); }
}

Box Outline::box() const {
    Box b{1e9f, 1e9f, -1e9f, -1e9f};
    for (const auto &c : contours)
        for (const Point p : c) b = {std::min(b.x0, p.x), std::min(b.y0, p.y), std::max(b.x1, p.x), std::max(b.y1, p.y)};
    return contours.empty() ? Box{} : b;
}

Bytes OutlineFont::table(const char *tag) const {
    for (unsigned i = 0; i < u16(file_, 4); ++i) {
        const std::size_t at = 12 + std::size_t{i} * 16;
        if (at + 16 <= file_.size() && !std::memcmp(file_.data() + at, tag, 4)) return part(file_, u32(file_, at + 8), u32(file_, at + 12));
    }
    return {};
}

OutlineFont::OutlineFont(Bytes file) : file_(file) {
    const Bytes cmap = table("cmap");
    for (unsigned i = 0; i < u16(cmap, 2); ++i) {
        const Bytes sub = part(cmap, u32(cmap, 8 + std::size_t{i} * 8), cmap.size());
        if (u16(cmap, 4 + std::size_t{i} * 8) == 3 && u16(sub, 0) == 4) cmap_ = sub;
    }
    loca_ = table("loca"), glyf_ = table("glyf");
    const Bytes head = table("head"), hhea = table("hhea");
    long_loca_ = u16(head, 50) != 0;
    em_ = static_cast<float>(std::max(u16(head, 18), 1u)), hmtx_ = table("hmtx"), wide_ = u16(hhea, 34);
    if (!cmap_.empty() && !loca_.empty() && !glyf_.empty()) glyphs_ = u16(table("maxp"), 4);
}

unsigned OutlineFont::index(char32_t code) const {
    if (!valid() || code > 0xFFFF) return 0;
    const std::size_t twice = u16(cmap_, 6);
    for (std::size_t i = 0; i < twice; i += 2) {
        const unsigned end = u16(cmap_, 14 + i), start = u16(cmap_, 16 + twice + i);
        if (code > end) continue;
        if (code < start) return 0;
        const unsigned delta = u16(cmap_, 16 + 2 * twice + i), offset = u16(cmap_, 16 + 3 * twice + i);
        unsigned g = static_cast<unsigned>(code);
        if (offset && (g = u16(cmap_, 16 + 3 * twice + i + offset + 2 * (static_cast<std::size_t>(code) - start))) == 0) return 0;
        return (g + delta) & 0xFFFF;
    }
    return 0;
}

Outline OutlineFont::glyph(char32_t code) const {
    Outline out;
    static constexpr float same[6] = {1, 0, 0, 1, 0, 0};
    if (const unsigned g = index(code)) add(out, g, same, 0);
    return out;
}

float OutlineFont::advance(char32_t code) const {
    const unsigned g = index(code);
    return g && wide_ ? static_cast<float>(u16(hmtx_, std::size_t{std::min(g, wide_ - 1)} * 4)) : 0.0f;
}

void OutlineFont::add(Outline &out, unsigned glyph, const float m[6], int depth) const {
    if (glyph >= glyphs_ || depth > 4) return;
    const auto at = [&](unsigned i) { return long_loca_ ? std::size_t{u32(loca_, std::size_t{i} * 4)} : std::size_t{u16(loca_, std::size_t{i} * 2)} * 2; };
    if (at(glyph + 1) <= at(glyph)) return;
    const Bytes g = part(glyf_, at(glyph), at(glyph + 1) - at(glyph));
    const int contours = s16(g, 0);
    if (contours < 0) {  // letra con piezas: la base y su tilde
        std::size_t p = 10;
        for (unsigned flags = 0x20; flags & 0x20 && p < g.size();) {
            flags = u16(g, p);
            const unsigned piece = u16(g, p + 2);
            p += 4;
            float n[6] = {1, 0, 0, 1, 0, 0};
            if (flags & 1) n[4] = static_cast<float>(s16(g, p)), n[5] = static_cast<float>(s16(g, p + 2)), p += 4;
            else n[4] = static_cast<std::int8_t>(u8(g, p)), n[5] = static_cast<std::int8_t>(u8(g, p + 1)), p += 2;
            if (!(flags & 2)) return;  // piezas encajadas por puntos: esta fuente no las usa en lo que se dibuja
            const auto scale = [&] { const float v = static_cast<float>(s16(g, p)) / 16384.0f; p += 2; return v; };
            if (flags & 8) n[0] = n[3] = scale();
            else if (flags & 0x40) n[0] = scale(), n[3] = scale();
            else if (flags & 0x80) n[0] = scale(), n[1] = scale(), n[2] = scale(), n[3] = scale();
            const float c[6] = {m[0] * n[0] + m[2] * n[1], m[1] * n[0] + m[3] * n[1], m[0] * n[2] + m[2] * n[3], m[1] * n[2] + m[3] * n[3],
                                m[0] * n[4] + m[2] * n[5] + m[4], m[1] * n[4] + m[3] * n[5] + m[5]};
            add(out, piece, c, depth + 1);
        }
        return;
    }
    if (contours == 0) return;
    const std::size_t points = u16(g, 10 + 2 * (static_cast<std::size_t>(contours) - 1)) + 1u;
    std::size_t p = 10 + 2 * static_cast<std::size_t>(contours);
    p += 2 + u16(g, p);
    std::vector<std::uint8_t> flags;
    while (flags.size() < points && p < g.size()) {
        const auto f = static_cast<std::uint8_t>(u8(g, p++));
        flags.insert(flags.end(), f & 8 ? u8(g, p++) + 1u : 1u, f);
    }
    if (flags.size() < points) return;
    std::vector<Point> xy(points);
    for (int axis = 0; axis < 2; ++axis) {
        int v = 0;
        for (std::size_t i = 0; i < points; ++i) {
            const unsigned f = flags[i] >> axis;
            if (f & 2) v += f & 0x10 ? static_cast<int>(u8(g, p)) : -static_cast<int>(u8(g, p)), ++p;
            else if (!(f & 0x10)) v += s16(g, p), p += 2;
            (axis ? xy[i].y : xy[i].x) = static_cast<float>(v);
        }
    }
    std::size_t first = 0;
    for (int c = 0; c < contours; ++c) {
        const std::size_t end = std::min<std::size_t>(u16(g, 10 + 2 * static_cast<std::size_t>(c)) + 1u, points), n = end - std::min(first, end);
        if (n >= 2) {
            const auto point = [&](std::size_t i) { const Point q = xy[first + i % n]; return Point{m[0] * q.x + m[2] * q.y + m[4], m[1] * q.x + m[3] * q.y + m[5]}; };
            const auto on = [&](std::size_t i) { return (flags[first + i % n] & 1) != 0; };
            const auto middle = [](Point a, Point b) { return Point{(a.x + b.x) / 2, (a.y + b.y) / 2}; };
            std::vector<Point> line;
            Point from = on(0) ? point(0) : on(n - 1) ? point(n - 1) : middle(point(0), point(n - 1));
            line.push_back(from);
            for (std::size_t i = on(0) ? 1 : 0; i < n + (on(0) ? 1 : 0); ++i) {
                if (on(i)) { line.push_back(from = point(i)); continue; }
                const Point control = point(i), to = on(i + 1) ? point(i + 1) : middle(control, point(i + 1));
                for (int k = 1; k <= 8; ++k) {
                    const float t = static_cast<float>(k) / 8, s = 1 - t;
                    line.push_back({s * s * from.x + 2 * s * t * control.x + t * t * to.x, s * s * from.y + 2 * s * t * control.y + t * t * to.y});
                }
                from = to;
                if (on(i + 1)) ++i;
            }
            out.contours.push_back(std::move(line));
        }
        first = end;
    }
}

std::vector<std::uint8_t> cover(const Outline &outline, const std::function<Point(Point)> &place, int width, int height, float bold_x, float bold_y) {
    constexpr int kRows = 8;  // filas por píxel; en horizontal la cobertura es exacta
    std::vector<std::uint8_t> out(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    struct Cross { float x; int turn; };
    const int rows = height * kRows, reach = std::max(0, static_cast<int>(std::lround(bold_y / 2 * kRows)));
    std::vector<std::vector<Cross>> cross(static_cast<std::size_t>(rows + 2 * reach));
    for (const auto &c : outline.contours) {
        for (std::size_t i = 0; i < c.size(); ++i) {
            Point a = place(c[i]), b = place(c[(i + 1) % c.size()]);
            if (a.y == b.y) continue;
            const int turn = a.y < b.y ? 1 : -1;
            if (turn < 0) std::swap(a, b);
            const float slope = (b.x - a.x) / (b.y - a.y);
            const int first = std::max(-reach, static_cast<int>(std::ceil(a.y * kRows - 0.5f))), last = std::min(rows + reach, static_cast<int>(std::ceil(b.y * kRows - 0.5f)));
            for (int r = first; r < last; ++r) cross[static_cast<std::size_t>(r + reach)].push_back({a.x + ((static_cast<float>(r) + 0.5f) / kRows - a.y) * slope, turn});
        }
    }
    using Span = std::pair<float, float>;
    std::vector<std::vector<Span>> inside(cross.size());
    for (std::size_t r = 0; r < cross.size(); ++r) {
        std::sort(cross[r].begin(), cross[r].end(), [](const Cross &a, const Cross &b) { return a.x < b.x; });
        int winding = 0;
        float from = 0;
        for (const Cross &k : cross[r]) {
            const int before = winding;
            winding += k.turn;
            if (before == 0 && winding != 0) from = k.x;
            else if (before != 0 && winding == 0) inside[r].push_back({from - bold_x / 2, k.x + bold_x / 2});
        }
    }
    std::vector<float> sum(static_cast<std::size_t>(width));
    std::vector<Span> spans;
    for (int y = 0; y < height; ++y) {
        std::fill(sum.begin(), sum.end(), 0.0f);
        for (int r = y * kRows; r < (y + 1) * kRows; ++r) {
            spans.clear();
            for (int k = r; k <= r + 2 * reach; ++k) spans.insert(spans.end(), inside[static_cast<std::size_t>(k)].begin(), inside[static_cast<std::size_t>(k)].end());
            std::sort(spans.begin(), spans.end());
            float done = 0;
            for (auto [a, b] : spans) {
                a = std::max(a, done), b = std::min(b, static_cast<float>(width));
                if (b <= a) continue;
                done = b;
                const int first = static_cast<int>(a), last = std::min(static_cast<int>(b), width - 1);
                for (int x = first; x <= last; ++x) sum[static_cast<std::size_t>(x)] += std::min(b, static_cast<float>(x + 1)) - std::max(a, static_cast<float>(x));
            }
        }
        for (int x = 0; x < width; ++x) out[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)] = static_cast<std::uint8_t>(std::lround(std::min(sum[static_cast<std::size_t>(x)] / kRows, 1.0f) * 255));
    }
    return out;
}

}
