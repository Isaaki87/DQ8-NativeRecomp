// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
//
// The sprites a SpriteOverlay (coregs/overlay.h) has taken from the game, by the buffer they belong to, and what every later
// batch does to them. No GPU here: the renderer gives the function that draws a batch the usual way.
#pragma once

#include "core2_draw_rules.hpp"
#include "../frontend/hw_batch.hpp"
#include "../frontend/hw_gs_registers.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace coregs::core2 {

class HeldSprites {
public:
    struct Source {  // the batch they came in
        BatchState state;
        int sheet = -1;
        std::int32_t image = -1;  // the sheet with its palette: GS memory may hold something else when they are drawn after all
    };
    struct Sprite {
        std::shared_ptr<const Source> source;
        Vertex corner[2];
        PixelRect rect;               // the pixels it covers
        PixelRect ink;                // of them, those with something to see
        std::array<float, 3> colour;  // 0..255, after what was laid over it
        float alpha = 0;              // 0..1
        int cell = -1;
        bool carried = false;         // by a copy: the corners are the whole cell's
        std::array<float, 4> texels;  // the cell's rectangle
        std::array<float, 4> cut;     // of it, what the scissor left: exact, however it is stretched later
        bool Cut() const { return cut[0] > texels[0] || cut[1] > texels[1] || cut[2] < texels[2] || cut[3] < texels[3]; }
    };
    struct Layer {
        std::uint32_t fbp = 0, fbw = 0;  // pages, 64 pixels
        std::vector<Sprite> sprites;
        PixelRect bounds;
        // The pages of the rows with sprites.
        std::uint32_t first = 0, last = 0;
    };
    struct Counters { std::uint64_t held = 0, returned = 0, dropped = 0, faded = 0, carried = 0, moved = 0; };
    // Draws a batch in the usual way with this sheet as its texture.
    using Draw = std::function<void(Batch &batch, std::int32_t image)>;

    Counters counters;

    // Textures kept in the top byte of 24-bit colours.
    static bool HighBits(std::uint32_t psm) { return psm == 0x1Bu || psm == 0x24u || psm == 0x2Cu; }

    bool Empty() const { return layers_.empty(); }
    void Clear() { layers_.clear(); }
    const Layer *Shown(std::uint32_t fbp, std::uint32_t fbw) const {
        for (const Layer &l : layers_) if (l.fbp == fbp && l.fbw == fbw) return &l;
        return nullptr;
    }

    // Standard alpha blending over a 32-bit colour buffer, with no test that can fail: what a layer on top can repeat.
    static bool Plain(const Batch &b) {
        const auto &c = b.state.ctx;
        const std::uint64_t prim = b.state.effectivePrim;
        const auto on = [&](unsigned bit) { return (prim >> bit & 1u) != 0; };
        return b.cls == PrimClass::Sprite && on(primbit::kTme) && on(primbit::kFst) && on(primbit::kAbe) && !on(primbit::kFge) &&
               (c.alpha & 0xFFu) == 0x44u && frame::Psm(c.frame) <= 1u && (frame::Fbmsk(c.frame) & 0xFFFFFFu) == 0 && Passes(b) &&
               zbuf::Zmsk(c.zbuf) == 1u && tex0::Tcc(c.tex0) == 1u && tex0::Tfx(c.tex0) == 0u && !(b.state.env.pabe & 1u);
    }

    // Pixels per texel. An unfiltered sprite that reads up to a texel more than its pixels shows each texel in one pixel, as on the
    // console, and only its last one would tell: it is not a smaller picture.
    static std::array<float, 2> Stretch(const Vertex &a, const Vertex &b, bool filtered) {
        const auto one = [&](std::int32_t from, std::int32_t to, std::uint32_t t0, std::uint32_t t1) {
            const float pixels = static_cast<float>(to - from), texels = static_cast<float>(t1) - static_cast<float>(t0);
            return !filtered && std::abs(pixels - texels) <= 16.0f ? 1.0f : pixels / texels;
        };
        return {one(a.x4, b.x4, a.u, b.u), one(a.y4, b.y4, a.v, b.v)};
    }
    static bool Filtered(const Source &s) { return (s.state.ctx.tex1 >> 5 & 1u) != 0; }

    Layer &LayerOf(std::uint32_t fbp, std::uint32_t fbw) {
        for (Layer &l : layers_) if (l.fbp == fbp && l.fbw == fbw) return l;
        layers_.push_back({fbp, fbw, {}, {}, 0, 0});
        return layers_.back();
    }

    void Hold(Layer &layer, Sprite sprite) {
        layer.sprites.push_back(std::move(sprite));
        ++counters.held;
    }
    // After sprites are added: a layer that would grow for ever goes back, and so does another one over the same pages.
    void Added(std::uint32_t fbp, std::uint32_t fbw, const Draw &draw) {
        Layer &to = LayerOf(fbp, fbw);
        Measure(to);
        for (Layer &l : layers_)
            if (&l == &to ? l.sprites.size() > 8192u : l.first <= to.last && to.first <= l.last) Return(l, std::vector<char>(l.sprites.size(), 1), draw);
        Sweep();
    }
    static void Measure(Layer &l) {
        l.bounds = PixelRect{};
        for (const Sprite &s : l.sprites) l.bounds = l.bounds.Empty() ? s.rect : UnionRects(l.bounds, s.rect);
        const std::uint32_t row = std::max(l.fbw, 1u);  // a page of 32-bit pixels is 64 x 32
        l.first = l.fbp + static_cast<std::uint32_t>(std::max(l.bounds.y0, 0)) / 32u * row;
        l.last = l.fbp + (static_cast<std::uint32_t>(std::max(l.bounds.y1, 0)) / 32u + 1u) * row - 1u;
    }

    // Everything back to the game's buffers: someone is about to read GS memory.
    void ReturnAll(const Draw &draw) {
        for (Layer &l : layers_) Return(l, std::vector<char>(l.sprites.size(), 1), draw);
        layers_.clear();
    }
    // The same for the buffers that meet a range of blocks.
    void ReturnBlocks(std::uint32_t first, std::uint32_t count, const Draw &draw) {
        if (count == 0) return;
        const std::uint32_t a = first / 32u, z = (first + count - 1u) / 32u;
        for (Layer &l : layers_)
            if ((l.first <= z && a <= l.last) || (z >= 512u && l.first <= z - 512u)) Return(l, std::vector<char>(l.sprites.size(), 1), draw);
        Sweep();
    }

    // Before a batch of the game is drawn.
    void Before(const Batch &b, const Draw &draw) {
        if (layers_.empty()) return;
        const auto &c = b.state.ctx;
        const std::uint32_t fbp = frame::Fbp(c.frame), fbw = frame::Fbw(c.frame);
        const bool colour = frame::Psm(c.frame) <= 1u;
        const bool writes = (frame::Fbmsk(c.frame) & 0xFFFFFFu) != 0xFFFFFFu;
        const bool textured = (b.state.effectivePrim >> primbit::kTme & 1u) != 0;
        const std::uint32_t tbp = tex0::Tbp0(c.tex0);
        Tiling(b);
        std::vector<Sprite> carried;
        // A layer under an opaque picture that does not come from itself goes first: the picture may read past its rows.
        if (writes && colour)
            for (Layer &l : layers_)
                if (l.fbp == fbp && l.fbw == fbw && !(textured && tbp == l.fbp * 32u)) Under(l, b, draw);
        if (textured) {
            const PixelRect uv = Footprint(b);
            Move move;
            for (Layer &l : layers_) {
                if (l.sprites.empty() || !Reads(b, uv, l)) continue;
                if (writes && l.fbp != fbp && Copies(b, l, move)) {
                    std::vector<char> cut(l.sprites.size(), 0);  // a sprite at the edge of the copy cannot be carried in part
                    bool any = false;
                    for (std::size_t i = 0; i < cut.size(); ++i)
                        if (const PixelRect to = move(l.sprites[i].ink); RectsOverlap(b.drawRect, to) && !Contains(b.drawRect, to)) cut[i] = 1, any = true;
                    if (any) Return(l, std::move(cut), draw);
                    for (Sprite s : l.sprites) {
                        s.ink = move(s.ink);
                        if (!Contains(b.drawRect, s.ink)) continue;
                        s.rect = IntersectRects(move(s.rect), b.drawRect);
                        // To the cell's own edges: the game's sprites read a texel more than they have, which a stretch would show.
                        Vertex &p = s.corner[0], &q = s.corner[1];
                        const auto [fu, fv] = Stretch(p, q, s.carried || Filtered(*s.source));
                        const float u0 = static_cast<float>(p.u), v0 = static_cast<float>(p.v), x0 = static_cast<float>(p.x4), y0 = static_cast<float>(p.y4);
                        s.carried = true;
                        const auto edge = [&](Vertex &v, float u, float t) { v.x4 = Whole(x0 + (u - u0) * fu), v.y4 = Whole(y0 + (t - v0) * fv), v.u = static_cast<std::uint32_t>(u), v.v = static_cast<std::uint32_t>(t); };
                        edge(p, s.texels[0] * 16, s.texels[1] * 16), edge(q, s.texels[2] * 16, s.texels[3] * 16);
                        for (Vertex &v : s.corner) v.x4 = Whole(static_cast<float>(v.x4) * move.kx + move.x * 16), v.y4 = Whole(static_cast<float>(v.y4) * move.ky + move.y * 16);
                        carried.push_back(std::move(s));
                    }
                } else Return(l, std::vector<char>(l.sprites.size(), 1), draw);
            }
        }
        if (writes) {
            const std::uint32_t row = std::max(fbw, 1u);
            const std::uint32_t first = fbp + static_cast<std::uint32_t>(std::max(b.drawRect.y0, 0)) / 32u * row;
            const std::uint32_t last = fbp + (static_cast<std::uint32_t>(std::max(b.drawRect.y1, 0)) / 32u + 1u) * row - 1u;
            for (Layer &l : layers_) {
                if (l.sprites.empty()) continue;
                if (l.fbp == fbp && l.fbw == fbw && colour) {
                    if (textured && tbp == l.fbp * 32u) Under(l, b, draw);
                } else if (!b.drawRect.Empty() && l.first <= last && first <= l.last) Return(l, std::vector<char>(l.sprites.size(), 1), draw);
            }
        }
        Sweep();
        if (!carried.empty()) {
            Layer &to = LayerOf(fbp, fbw);
            counters.carried += carried.size();
            to.sprites.insert(to.sprites.end(), std::make_move_iterator(carried.begin()), std::make_move_iterator(carried.end()));
            Added(fbp, fbw, draw);
        }
    }

private:
    static std::int32_t Whole(float v) { return static_cast<std::int32_t>(std::floor(v + 0.5f)); }
    struct Move {  // from the place in the buffer a copy reads to the place it writes
        float kx = 1, ky = 1, x = 0, y = 0;
        PixelRect operator()(const PixelRect &r) const {
            return {Whole(static_cast<float>(r.x0) * kx + x), Whole(static_cast<float>(r.y0) * ky + y), Whole(static_cast<float>(r.x1 + 1) * kx + x) - 1, Whole(static_cast<float>(r.y1 + 1) * ky + y) - 1};
        }
    };
    static bool Contains(const PixelRect &a, const PixelRect &b) { return a.x0 <= b.x0 && a.y0 <= b.y0 && a.x1 >= b.x1 && a.y1 >= b.y1; }
    static double Area(const PixelRect &r) { return r.Empty() ? 0.0 : static_cast<double>(r.x1 - r.x0 + 1) * (r.y1 - r.y0 + 1); }
    static bool Passes(const Batch &b) {
        const std::uint64_t t = b.state.ctx.test;
        return (test::Ate(t) == 0 || test::Atst(t) == 1u) && test::Date(t) == 0 && (test::Zte(t) == 0 || test::Ztst(t) == 1u) && (b.state.env.scanmsk & 2u) == 0;
    }

    // Whether the batch fills its whole rectangle, in one piece or in strips.
    void Tiling(const Batch &b) {
        double sum = 0;
        for (const PrimRecord &p : b.prims) {
            if (b.cls == PrimClass::Sprite) sum += Area(p.rect);
            else if (p.count == 3) {
                const Vertex *v = &b.vertices[p.first];
                sum += std::abs(static_cast<double>(v[1].x4 - v[0].x4) * (v[2].y4 - v[0].y4) - static_cast<double>(v[2].x4 - v[0].x4) * (v[1].y4 - v[0].y4)) / 512.0;
            }
        }
        const double whole = Area(b.drawRect);
        tiled_ = whole > 0 && std::abs(sum - whole) <= (b.cls == PrimClass::Sprite ? 0.5 : whole * 0.01);
    }

    // The batch's only colour, when it has one and no texture or fog.
    static const Vertex *Flat(const Batch &b) {
        const std::uint64_t prim = b.state.effectivePrim;
        if ((prim >> primbit::kTme & 1u) || (prim >> primbit::kFge & 1u) || b.vertices.empty()) return nullptr;
        const Vertex &a = b.vertices.back();
        // A sprite takes the colour of its second corner.
        for (std::size_t i = b.cls == PrimClass::Sprite ? 1 : 0; i < b.vertices.size(); i += b.cls == PrimClass::Sprite ? 2 : 1) {
            const Vertex &v = b.vertices[i];
            if (v.r != a.r || v.g != a.g || v.b != a.b || v.a != a.a) return nullptr;
        }
        return &a;
    }

    void Under(Layer &l, const Batch &b, const Draw &draw) {
        if (l.sprites.empty() || !RectsOverlap(l.bounds, b.drawRect)) return;
        const auto &c = b.state.ctx;
        const std::uint64_t prim = b.state.effectivePrim;
        const bool blends = (prim >> primbit::kAbe & 1u) != 0 || (prim >> primbit::kAa1 & 1u) != 0;
        const bool textured = (prim >> primbit::kTme & 1u) != 0;
        const bool whole = (frame::Fbmsk(c.frame) & 0xFFFFFFu) == 0 && Passes(b) && b.cls != PrimClass::Line && b.cls != PrimClass::Point;
        const std::uint32_t mode = static_cast<std::uint32_t>(c.alpha & 0xFFu);
        // Invisible: blended with its own alpha, which is 0.
        const auto unseen = [&](const PrimRecord &p) {
            if (!blends || mode != 0x44u || (textured && (tex0::Tfx(c.tex0) != 0 || tex0::Tcc(c.tex0) != 1u))) return false;
            for (std::uint32_t i = 0; i < p.count; ++i) if (b.vertices[p.first + i].a != 0) return false;
            return true;
        };
        const Vertex *flat = Flat(b);
        std::vector<char> give(l.sprites.size(), 0), gone(l.sprites.size(), 0);
        bool any = false, removed = false;
        const auto region = [&](const PixelRect &r, bool full) {
            for (std::size_t i = 0; i < l.sprites.size(); ++i) {
                Sprite &s = l.sprites[i];
                if (gone[i] || give[i]) continue;
                // An icon beside a letter may tread on the last pixel of its smoothing: that is not covering it.
                if (const PixelRect both = IntersectRects(r, s.ink); both.Empty() || (!Contains(r, s.ink) && (both.x1 <= both.x0 || both.y1 <= both.y0))) continue;
                if (whole && full && Contains(r, s.ink)) {
                    if (!blends) { gone[i] = 1, removed = true, ++counters.dropped; continue; }
                    if (flat && ((mode >> 4 & 3u) == 0 || (mode >> 4 & 3u) == 2u)) {
                        // ((A - B) * C >> 7) + D, which a mix of text and background goes through like either of them.
                        const float k = static_cast<float>((mode >> 4 & 3u) == 0 ? flat->a : static_cast<std::uint32_t>(c.alpha >> 32 & 0xFFu)) / 128.0f;
                        const float own[3] = {static_cast<float>(flat->r), static_cast<float>(flat->g), static_cast<float>(flat->b)};
                        for (std::size_t j = 0; j < 3; ++j) {
                            const auto pick = [&](std::uint32_t w) { return w == 0 ? own[j] : w == 1 ? s.colour[j] : 0.0f; };
                            s.colour[j] = std::clamp((pick(mode & 3u) - pick(mode >> 2 & 3u)) * k + pick(mode >> 6 & 3u), 0.0f, 255.0f);
                        }
                        ++counters.faded;
                        continue;
                    }
                }
                give[i] = 1, any = true;
            }
        };
        if (tiled_ && !(b.prims.size() == 1 && unseen(b.prims[0]))) region(b.drawRect, true);
        else for (const PrimRecord &p : b.prims) if (!p.rect.Empty() && !unseen(p)) region(p.rect, b.cls == PrimClass::Sprite);
        if (any) {
            // With a letter goes its shadow, which was drawn before. The letters beside it stay: they only meet at an edge.
            const auto same = [](const Sprite &a, const Sprite &b) {
                return a.cell == b.cell && std::abs(a.corner[0].x4 - b.corner[0].x4) <= 64 && std::abs(a.corner[0].y4 - b.corner[0].y4) <= 64;
            };
            for (std::size_t j = give.size(); j-- > 0;) {
                if (!give[j]) continue;
                for (std::size_t i = 0; i < j; ++i) if (!give[i] && !gone[i] && same(l.sprites[i], l.sprites[j])) give[i] = 1;
            }
            Return(l, give, draw, gone);
        } else if (removed) Erase(l, gone);
    }

    static void Erase(Layer &l, const std::vector<char> &out) {
        std::size_t n = 0;
        for (std::size_t i = 0; i < l.sprites.size(); ++i)
            if (!out[i]) { if (n != i) l.sprites[n] = std::move(l.sprites[i]); ++n; }
        l.sprites.resize(n);
        Measure(l);
    }

    void Return(Layer &l, std::vector<char> which, const Draw &draw, const std::vector<char> &gone = {}) {
        Batch batch;
        const Source *source = nullptr;
        PixelRect cut{};
        const auto flush = [&] {
            if (source && !batch.prims.empty()) draw(batch, source->image);
            batch = Batch{};
        };
        for (std::size_t i = 0; i < l.sprites.size(); ++i) {
            if (!which[i]) continue;
            Sprite &s = l.sprites[i];
            // In the buffer it was carried to, the scissor it was drawn with is of another size: only what it cut there still counts.
            const PixelRect window = !s.carried ? PixelRect{} : s.Cut() ? s.rect : PixelRect{0, 0, 2047, 2047};
            if (s.source.get() != source || window.x0 != cut.x0 || window.y0 != cut.y0 || window.x1 != cut.x1 || window.y1 != cut.y1) {
                flush();
                cut = window;
                source = s.source.get();
                batch.state = source->state;
                batch.state.ctx.frame = (batch.state.ctx.frame & ~0x3F01FFull) | l.fbp | (static_cast<std::uint64_t>(l.fbw) << 16);
                if (s.carried) batch.state.ctx.tex1 |= 0x60u;  // the copy that carried it was filtered
                if (s.carried) batch.state.ctx.scissor = static_cast<std::uint64_t>(cut.x0) | static_cast<std::uint64_t>(cut.x1) << 16 | static_cast<std::uint64_t>(cut.y0) << 32 | static_cast<std::uint64_t>(cut.y1) << 48;
                batch.cls = PrimClass::Sprite;
            }
            batch.prims.push_back({PrimType::Sprite, static_cast<std::uint32_t>(batch.vertices.size()), 2, s.rect});
            batch.drawRect = batch.drawRect.Empty() ? s.rect : UnionRects(batch.drawRect, s.rect);
            for (Vertex v : s.corner) {
                const auto back = [](float t) { return static_cast<std::uint8_t>(std::lround(std::ceil(t * 128.0f / 255.0f - 0.001f))); };
                if (s.carried) v.x4 -= 8, v.y4 -= 8;
                v.r = back(s.colour[0]), v.g = back(s.colour[1]), v.b = back(s.colour[2]);
                batch.vertices.push_back(v);
            }
            ++counters.returned;
        }
        flush();
        if (!gone.empty()) for (std::size_t i = 0; i < which.size(); ++i) which[i] = static_cast<char>(which[i] | gone[i]);
        Erase(l, which);
    }

    void Sweep() { std::erase_if(layers_, [](const Layer &l) { return l.sprites.empty(); }); }

    // The texels a batch may read, filtering included.
    static PixelRect Footprint(const Batch &b) {
        const auto &c = b.state.ctx;
        const float w = static_cast<float>(1u << tex0::Tw(c.tex0)), h = static_cast<float>(1u << tex0::Th(c.tex0));
        const bool fst = (b.state.effectivePrim >> primbit::kFst & 1u) != 0;
        float x0 = 4096, y0 = 4096, x1 = 0, y1 = 0;
        for (const Vertex &v : b.vertices) {
            const float q = v.q != 0 ? v.q : 1.0f, u = fst ? static_cast<float>(v.u) / 16.0f : v.s / q * w, t = fst ? static_cast<float>(v.v) / 16.0f : v.t / q * h;
            x0 = std::min(x0, u), x1 = std::max(x1, u), y0 = std::min(y0, t), y1 = std::max(y1, t);
        }
        if (b.cls == PrimClass::Sprite && fst && b.vertices.size() >= 2) {
            // A sprite's last pixel is a step before its corner.
            const bool filtered = (c.tex1 >> 5 & 3u) != 0;
            const auto last = [&](float t0, float t1, std::int32_t p0, std::int32_t p1) {
                const float step = p1 > p0 && t1 > t0 ? (t1 - t0) * 16.0f / static_cast<float>(p1 - p0) : 0.0f;
                return std::max(t0, std::ceil(t1 - step + (filtered ? 0.5f : 0.0f)));
            };
            float ex = 0, ey = 0;
            for (std::size_t i = 0; i + 1 < b.vertices.size(); i += 2) {
                const Vertex &p = b.vertices[i], &q = b.vertices[i + 1];
                ex = std::max({ex, static_cast<float>(p.u) / 16.0f, last(static_cast<float>(p.u) / 16.0f, static_cast<float>(q.u) / 16.0f, p.x4, q.x4)});
                ey = std::max({ey, static_cast<float>(p.v) / 16.0f, last(static_cast<float>(p.v) / 16.0f, static_cast<float>(q.v) / 16.0f, p.y4, q.y4)});
            }
            x1 = std::min(x1, ex), y1 = std::min(y1, ey);
        }
        if (!(x0 >= 0 && y0 >= 0 && x1 <= w && y1 <= h)) return {0, 0, static_cast<std::int32_t>(w) - 1, static_cast<std::int32_t>(h) - 1};  // it repeats
        return {static_cast<std::int32_t>(x0), static_cast<std::int32_t>(y0), std::min(static_cast<std::int32_t>(x1), static_cast<std::int32_t>(w) - 1),
                std::min(static_cast<std::int32_t>(y1), static_cast<std::int32_t>(h) - 1)};
    }

    static bool Reads(const Batch &b, const PixelRect &uv, const Layer &l) {
        const auto &c = b.state.ctx;
        const auto psm = memory::decodePsm(tex0::Psm(c.tex0));
        const memory::PsmInfo &info = memory::psmInfo(psm.value_or(memory::Psm::Ct32));
        if (HighBits(tex0::Psm(c.tex0))) return false;
        const std::uint32_t row = std::max(1u, (std::max(tex0::Tbw(c.tex0), 1u) * 64u + info.pageWidth - 1u) / info.pageWidth);
        const std::uint32_t base = tex0::Tbp0(c.tex0) / 32u, spill = tex0::Tbp0(c.tex0) % 32u ? 1u : 0u;
        const std::uint32_t first = base + static_cast<std::uint32_t>(uv.y0) / info.pageHeight * row;
        const std::uint32_t last = base + (static_cast<std::uint32_t>(uv.y1) / info.pageHeight + 1u) * row - 1u + spill;
        if (l.first > last || first > l.last) return false;
        // The same buffer read as it is: only the rows and columns that are read matter.
        if (tex0::Tbp0(c.tex0) == l.fbp * 32u && tex0::Tbw(c.tex0) == l.fbw && tex0::Psm(c.tex0) <= 1u) return RectsOverlap(uv, l.bounds);
        return true;
    }

    // A picture of the layer's buffer, opaque and about as large: the shown frame, which may have more rows than the drawn one.
    bool Copies(const Batch &b, const Layer &l, Move &m) const {
        const auto &c = b.state.ctx;
        if (b.cls != PrimClass::Sprite || !tiled_ || (b.state.effectivePrim >> primbit::kAbe & 1u) || !(b.state.effectivePrim >> primbit::kFst & 1u) || !Passes(b)) return false;
        if (tex0::Tbp0(c.tex0) != l.fbp * 32u || tex0::Tbw(c.tex0) != l.fbw || frame::Fbw(c.frame) != l.fbw || tex0::Psm(c.tex0) > 1u || frame::Psm(c.frame) > 1u) return false;
        if ((frame::Fbmsk(c.frame) & 0xFFFFFFu) != 0) return false;
        for (std::size_t i = 0; i + 1 < b.vertices.size(); i += 2) {
            const Vertex &p = b.vertices[i], &q = b.vertices[i + 1];
            if (q.u <= p.u || q.v <= p.v || q.x4 <= p.x4 || q.y4 <= p.y4) return false;
            if (tex0::Tfx(c.tex0) == 0 && (q.r != 128 || q.g != 128 || q.b != 128)) return false;
            if (i == 0) {
                m.kx = static_cast<float>(q.x4 - p.x4) / static_cast<float>(q.u - p.u), m.ky = static_cast<float>(q.y4 - p.y4) / static_cast<float>(q.v - p.v);
                if (std::abs(m.kx - 1) < 0.01f) m.kx = 1;  // half a texel less at an edge is not a scale
                if (std::abs(m.ky - 1) < 0.01f) m.ky = 1;
                if (m.kx < 0.8f || m.kx > 1.5f || m.ky < 0.8f || m.ky > 1.5f) return false;
                m.x = (static_cast<float>(p.x4) - static_cast<float>(p.u) * m.kx) / 16, m.y = (static_cast<float>(p.y4) - static_cast<float>(p.v) * m.ky) / 16;
            }
            for (const Vertex *v : {&p, &q})
                if (std::abs(static_cast<float>(v->u) / 16 * m.kx + m.x - static_cast<float>(v->x4) / 16) > 1 || std::abs(static_cast<float>(v->v) / 16 * m.ky + m.y - static_cast<float>(v->y4) / 16) > 1) return false;
        }
        // Less than a pixel is only how the texels are met. A filtered copy that reads U at pixel U takes half of the texel before:
        // everything in it is half a pixel further on.
        const float half = (c.tex1 >> 5 & 1u) != 0 ? 0.5f : 0.0f;
        m.x = (std::abs(m.x) < 1 ? 0 : m.x) + half, m.y = (std::abs(m.y) < 1 ? 0 : m.y) + half;
        return true;
    }

    std::vector<Layer> layers_;
    bool tiled_ = false;
};

}  // namespace coregs::core2
