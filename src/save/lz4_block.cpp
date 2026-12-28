// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "save/lz4_block.hpp"

#include <cstring>

namespace alchemy::save {
namespace {
constexpr std::size_t kMinMatch = 4, kLastLiterals = 5, kMatchLimit = 12, kMaxOffset = 65535;
constexpr int kHashBits = 14;

std::uint32_t load(const std::uint8_t *p) { std::uint32_t v; std::memcpy(&v, p, 4); return v; }
void length(std::vector<std::uint8_t> &out, std::size_t n) {
    for (; n >= 255; n -= 255) out.push_back(255);
    out.push_back(static_cast<std::uint8_t>(n));
}
void sequence(std::vector<std::uint8_t> &out, const std::uint8_t *literals, std::size_t count, std::size_t offset, std::size_t match) {
    const std::size_t m = match ? match - kMinMatch : 0;
    out.push_back(static_cast<std::uint8_t>((count < 15 ? count : 15) << 4 | (m < 15 ? m : 15)));
    if (count >= 15) length(out, count - 15);
    out.insert(out.end(), literals, literals + count);
    if (!match) return;
    out.push_back(static_cast<std::uint8_t>(offset)), out.push_back(static_cast<std::uint8_t>(offset >> 8));
    if (m >= 15) length(out, m - 15);
}
}

std::vector<std::uint8_t> lz4_compress(std::span<const std::uint8_t> in) {
    std::vector<std::uint8_t> out;
    out.reserve(in.size() / 2 + 64);
    std::vector<std::uint32_t> table(std::size_t{1} << kHashBits, 0);  // posición + 1
    const std::uint8_t *p = in.data();
    const std::size_t n = in.size();
    std::size_t anchor = 0, at = 0;
    while (n > kMatchLimit && at < n - kMatchLimit) {
        const std::uint32_t v = load(p + at);
        std::uint32_t &slot = table[v * 2654435761u >> (32 - kHashBits)];
        const std::size_t candidate = slot;
        slot = static_cast<std::uint32_t>(at + 1);
        if (!candidate || at - (candidate - 1) > kMaxOffset || load(p + candidate - 1) != v) {
            at += 1 + ((at - anchor) >> 6);  // acelera en datos que no comprimen
            continue;
        }
        std::size_t from = candidate - 1, len = kMinMatch;
        while (at + len < n - kLastLiterals && p[from + len] == p[at + len]) ++len;
        while (at > anchor && from > 0 && p[at - 1] == p[from - 1]) --at, --from, ++len;
        sequence(out, p + anchor, at - anchor, at - from, len);
        at += len, anchor = at;
    }
    sequence(out, p + anchor, n - anchor, 0, 0);
    return out;
}

bool lz4_decompress(std::span<const std::uint8_t> in, std::span<std::uint8_t> out) {
    std::size_t i = 0, o = 0;
    const auto more = [&](std::size_t &n) {
        for (;;) {
            if (i >= in.size()) return false;
            const std::uint8_t b = in[i++];
            n += b;
            if (n > out.size()) return false;
            if (b != 255) return true;
        }
    };
    while (i < in.size()) {
        const std::uint8_t token = in[i++];
        std::size_t literals = token >> 4;
        if (literals == 15 && !more(literals)) return false;
        if (literals > in.size() - i || literals > out.size() - o) return false;
        if (literals) std::memcpy(out.data() + o, in.data() + i, literals);
        i += literals, o += literals;
        if (i == in.size()) return o == out.size() && !(token & 15);
        if (in.size() - i < 2) return false;
        const std::size_t offset = in[i] | in[i + 1] << 8;
        i += 2;
        std::size_t match = token & 15;
        if (match == 15 && !more(match)) return false;
        match += kMinMatch;
        if (!offset || offset > o || match > out.size() - o) return false;
        if (offset >= match) std::memcpy(out.data() + o, out.data() + o - offset, match);
        else for (std::size_t k = 0; k < match; ++k) out[o + k] = out[o + k - offset];
        o += match;
    }
    return false;
}

}
