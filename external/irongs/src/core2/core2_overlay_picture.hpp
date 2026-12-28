// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
//
// What HeldSprites keeps of the shown buffer, turned into the words of core2_present_scale.comp's mode 5.
#pragma once

#include "core2_held_sprites.hpp"
#include "coregs/overlay.h"

#include <cstring>
#include <map>

namespace coregs::core2 {

class OverlayPicture {
public:
    static constexpr std::uint32_t kWidth = 1024;  // of the image that holds the words
    struct Place {  // from buffer pixels to output pixels
        float scaleX = 1, scaleY = 1, x = 0, y = 0;
        std::uint32_t width = 0, height = 0;
        bool operator==(const Place &) const = default;
    };
    struct Quad { std::uint32_t corner, size, colour, cover; std::int32_t x0, y0, x1, y1; };

    const std::vector<std::uint32_t> &Words() const { return words_; }
    std::uint32_t TilesAcross() const { return across_; }

    // True when the words are new. Empty words: nothing to show.
    bool Build(const HeldSprites::Layer &layer, SpriteOverlay &overlay, const Place &place) {
        key_.clear();
        const auto add = [&](const auto &v) { const auto *p = reinterpret_cast<const std::uint8_t *>(&v); key_.insert(key_.end(), p, p + sizeof v); };
        add(place);
        for (const HeldSprites::Sprite &s : layer.sprites) {
            for (const Vertex &v : s.corner) add(v.x4), add(v.y4), add(v.u), add(v.v);
            add(s.cut), add(s.colour), add(s.alpha), add(s.cell), add(s.source->sheet);
        }
        if (key_ == last_) return false;
        last_ = key_;
        quads_.clear(), cover_.clear();
        std::map<std::array<int, 9>, Quad> seen;
        for (std::size_t i = 0; i < layer.sprites.size(); ++i) {
            const HeldSprites::Sprite &s = layer.sprites[i];
            // A copy of a letter drawn just after it, a few pixels away, is on top of it.
            bool under = false;
            for (std::size_t j = i + 1; j < std::min(i + 24, layer.sprites.size()) && !under; ++j) {
                const HeldSprites::Sprite &o = layer.sprites[j];
                under = o.cell == s.cell && (o.colour != s.colour || o.alpha != s.alpha) && std::abs(o.corner[0].x4 - s.corner[0].x4) <= 64 && std::abs(o.corner[0].y4 - s.corner[0].y4) <= 64;
            }
            const std::uint32_t alpha = static_cast<std::uint32_t>(std::lround(std::min(s.alpha, 1.0f) * 255.0f));
            if (alpha == 0) continue;
            const Vertex &a = s.corner[0], &b = s.corner[1];
            const float u0 = static_cast<float>(a.u) / 16, v0 = static_cast<float>(a.v) / 16, x0 = static_cast<float>(a.x4) / 16, y0 = static_cast<float>(a.y4) / 16;
            const auto [kx, ky] = HeldSprites::Stretch(a, b, s.carried || HeldSprites::Filtered(*s.source));
            const int left = Round((x0 + (s.texels[0] - u0) * kx) * place.scaleX + place.x), top = Round((y0 + (s.texels[1] - v0) * ky) * place.scaleY + place.y);
            const int width = Round((s.texels[2] - s.texels[0]) * kx * place.scaleX), height = Round((s.texels[3] - s.texels[1]) * ky * place.scaleY);
            if (width < 1 || height < 1 || width > 2048 || height > 2048) continue;
            // Cut by the scissor: the cut side, in output pixels.
            int cx0 = INT32_MIN, cy0 = INT32_MIN, cx1 = INT32_MAX, cy1 = INT32_MAX;
            if (s.cut[0] > s.texels[0]) cx0 = Round((s.cut[0] - s.texels[0]) * kx * place.scaleX);
            if (s.cut[1] > s.texels[1]) cy0 = Round((s.cut[1] - s.texels[1]) * ky * place.scaleY);
            if (s.cut[2] < s.texels[2]) cx1 = Round((s.cut[2] - s.texels[0]) * kx * place.scaleX);
            if (s.cut[3] < s.texels[3]) cy1 = Round((s.cut[3] - s.texels[1]) * ky * place.scaleY);
            const auto [it, fresh] = seen.try_emplace({s.source->sheet, s.cell, width, height, cx0, cy0, cx1, cy1, under});
            Quad &q = it->second;
            if (fresh) {
                const SpriteOverlay::Cover c = overlay.cover(s.source->sheet, s.cell, width, height, under);
                q = {};
                q.x0 = std::max(c.x, cx0), q.y0 = std::max(c.y, cy0), q.x1 = std::min(c.x + c.width, cx1), q.y1 = std::min(c.y + c.height, cy1);
                if (!c.bytes || q.x1 <= q.x0 || q.y1 <= q.y0) q.x1 = q.x0;
                else {
                    const std::size_t w = static_cast<std::size_t>(q.x1 - q.x0), row = (w + 3) / 4;
                    q.cover = static_cast<std::uint32_t>(cover_.size());
                    q.size = static_cast<std::uint32_t>(w) | static_cast<std::uint32_t>(q.y1 - q.y0) << 16;
                    cover_.resize(cover_.size() + row * static_cast<std::size_t>(q.y1 - q.y0));
                    for (int y = q.y0; y < q.y1; ++y)
                        std::memcpy(cover_.data() + q.cover + row * static_cast<std::size_t>(y - q.y0), c.bytes + static_cast<std::ptrdiff_t>(y - c.y) * c.width + (q.x0 - c.x), w);
                }
            }
            if (q.x1 == q.x0) continue;
            Quad placed = q;
            placed.x0 += left, placed.x1 += left, placed.y0 += top, placed.y1 += top;
            if (placed.x1 <= 0 || placed.y1 <= 0 || placed.x0 >= static_cast<int>(place.width) || placed.y0 >= static_cast<int>(place.height)) continue;
            placed.corner = static_cast<std::uint32_t>(placed.x0 + 32768) | static_cast<std::uint32_t>(placed.y0 + 32768) << 16;
            placed.colour = Byte(s.colour[0]) | Byte(s.colour[1]) << 8 | Byte(s.colour[2]) << 16 | alpha << 24;
            quads_.push_back(placed);
        }
        words_.clear();
        if (quads_.empty()) return true;
        across_ = (place.width + 15) / 16;
        const std::uint32_t tiles = across_ * ((place.height + 15) / 16);
        words_.assign(tiles + 1, 0);
        const auto each = [&](const Quad &q, auto &&f) {
            const std::uint32_t tx1 = (std::min<std::uint32_t>(static_cast<std::uint32_t>(q.x1), place.width) - 1) / 16, ty1 = (std::min<std::uint32_t>(static_cast<std::uint32_t>(q.y1), place.height) - 1) / 16;
            for (std::uint32_t ty = static_cast<std::uint32_t>(std::max(q.y0, 0)) / 16; ty <= ty1; ++ty)
                for (std::uint32_t tx = static_cast<std::uint32_t>(std::max(q.x0, 0)) / 16; tx <= tx1; ++tx) f(ty * across_ + tx);
        };
        for (const Quad &q : quads_) each(q, [&](std::uint32_t t) { ++words_[t + 1]; });
        words_[0] = tiles + 1;
        for (std::uint32_t t = 0; t < tiles; ++t) words_[t + 1] += words_[t];
        std::vector<std::uint32_t> next(words_.begin(), words_.end() - 1);
        const std::uint32_t quads = words_[tiles], cover = quads + static_cast<std::uint32_t>(quads_.size()) * 4;
        words_.resize(cover);
        for (std::size_t i = 0; i < quads_.size(); ++i) {
            const std::uint32_t at = quads + static_cast<std::uint32_t>(i) * 4;
            each(quads_[i], [&](std::uint32_t t) { words_[next[t]++] = at; });
            words_[at] = quads_[i].corner, words_[at + 1] = quads_[i].size, words_[at + 2] = quads_[i].colour, words_[at + 3] = cover + quads_[i].cover;
        }
        words_.insert(words_.end(), cover_.begin(), cover_.end());
        words_.resize((words_.size() + kWidth - 1) / kWidth * kWidth);
        return true;
    }

private:
    static int Round(float v) { return static_cast<int>(std::floor(v + 0.5f)); }
    static std::uint32_t Byte(float v) { return static_cast<std::uint32_t>(std::clamp(std::lround(v), 0l, 255l)); }
    std::vector<std::uint8_t> key_, last_;
    std::vector<std::uint32_t> words_, cover_;
    std::vector<Quad> quads_;
    std::uint32_t across_ = 0;
};

}  // namespace coregs::core2
