// SPDX-License-Identifier: Apache-2.0
// Anadido por DQ8 Native Recomp (2026-12-26). No procede de IronGS.
//
// La evaluacion de src/pixel/hw_gs_exact.hpp, paso a paso y con enteros de 32 bits (Shader Model 5.0 no tiene mas). Un numero de 64
// bits es uvec2(baja, alta), en complemento a dos.
layout(std430, set = 0, binding = 6) readonly buffer ExactBlock { uint words[]; } exact_in;

uvec2 hw64_add(uvec2 a, uvec2 b) {
    const uint lo = a.x + b.x;
    return uvec2(lo, a.y + b.y + (lo < a.x ? 1u : 0u));
}
uvec2 hw64_neg(uvec2 a) { return uvec2(0u - a.x, ~a.y + (a.x == 0u ? 1u : 0u)); }
// a * d con |d| < 2^15.
uvec2 hw64_mul(uvec2 a, int d) {
    const uint m = uint(abs(d));
    const uint low = (a.x & 0xFFFFu) * m, mid = (a.x >> 16) * m + (low >> 16);
    const uvec2 r = uvec2((mid << 16) | (low & 0xFFFFu), a.y * m + (mid >> 16));
    return d < 0 ? hw64_neg(r) : r;
}
uvec2 hw64_shl(uvec2 a, uint n) {
    if (n == 0u) return a;
    if (n >= 64u) return uvec2(0u);
    if (n >= 32u) return uvec2(0u, a.x << (n - 32u));
    return uvec2(a.x << n, (a.y << n) | (a.x >> (32u - n)));
}
uvec2 hw64_sar(uvec2 a, uint n) {
    const uint sign = uint(int(a.y) >> 31);
    if (n == 0u) return a;
    if (n >= 63u) return uvec2(sign);
    if (n == 32u) return uvec2(a.y, sign);
    if (n > 32u) return uvec2(uint(int(a.y) >> int(n - 32u)), sign);
    return uvec2((a.x >> n) | (a.y << (32u - n)), uint(int(a.y) >> int(n)));
}
int hw64_msb(uvec2 a) { return a.y != 0u ? 32 + findMSB(a.y) : findMSB(a.x); }  // sin signo, a != 0
bool hw64_less(uvec2 a, uvec2 b) { return a.y == b.y ? a.x < b.x : int(a.y) < int(b.y); }  // con signo

int exact32(uint at, ivec2 d) {
    const uint v = exact_in.words[at] + exact_in.words[at + 1u] * uint(d.x) + exact_in.words[at + 2u] * uint(d.y);
    return clamp(int(v) >> 22, 0, 255);
}
uvec2 exact64(uint at, ivec2 d) {
    const uvec2 base = uvec2(exact_in.words[at], exact_in.words[at + 1u]);
    const uvec2 gx = uvec2(exact_in.words[at + 2u], exact_in.words[at + 3u]);
    const uvec2 gy = uvec2(exact_in.words[at + 4u], exact_in.words[at + 5u]);
    return hw64_add(base, hw64_add(hw64_mul(gx, d.x), hw64_mul(gy, d.y)));
}

ivec4 exact_colour(uint at, ivec2 d) { return ivec4(exact32(at + 4u, d), exact32(at + 7u, d), exact32(at + 10u, d), exact32(at + 13u, d)); }
int exact_fog(uint at, ivec2 d) { return exact32(at + 16u, d); }
uint exact_z(uint at, ivec2 d) {
    const uvec2 z = exact64(at + 20u, d);
    if (int(z.y) < 0) return 0u;
    if ((z.y >> 24) != 0u) return 0xFFFFFFFFu;
    return (z.y << 8) | (z.x >> 24);
}

const int kExactTexelLimit = 1 << 20;
int exact_quotient(uvec2 s, uvec2 qn, int m) {
    const bool negative = int(s.y) < 0;
    if (m <= 0) {
        s = hw64_sar(s, uint(-m));
    } else {
        const uvec2 size = negative ? hw64_neg(s) : s;
        if ((size.x | size.y) != 0u) {
            if (hw64_msb(size) + m >= 52) return negative ? -kExactTexelLimit : kExactTexelLimit - 1;
            s = hw64_shl(s, uint(m));
        }
    }
    s = hw64_add(s, uvec2(qn.x >> 10, 0u));
    const uvec2 top = uvec2(qn.x << 20, qn.x >> 12);
    if (!hw64_less(s, top)) return kExactTexelLimit - 1;
    if (hw64_less(s, hw64_neg(top))) return -kExactTexelLimit;
    // La estimacion falla en menos de 2; el resto, modulo 2^32 y con signo, dice cuanto.
    int r = int(floor((float(int(s.y)) * 4294967296.0 + float(s.x)) / float(qn.x)));
    int rest = int(s.x - uint(r) * qn.x);
    const int q = int(qn.x);
    for (int i = 0; i < 2; ++i) {
        if (rest < 0) { rest += q; --r; }
        else if (rest >= q) { rest -= q; ++r; }
    }
    return r;
}
ivec2 exact_texel(uint at, ivec2 d, bool fst) {
    uvec2 s = exact64(at + 26u, d), t = exact64(at + 32u, d);
    if (fst) return ivec2(int((s.y << 8) | (s.x >> 24)), int((t.y << 8) | (t.x >> 24)));
    uvec2 q = exact64(at + 38u, d);
    if (int(q.y) < 0) { q = hw64_neg(q); s = hw64_neg(s); t = hw64_neg(t); }
    if ((q.x | q.y) == 0u) q.x = 1u;
    const int n = hw64_msb(q) - 28;
    const uvec2 qn = n >= 0 ? hw64_sar(q, uint(n)) : hw64_shl(q, uint(-n));
    return ivec2(exact_quotient(s, qn, int(exact_in.words[at + 2u]) - n), exact_quotient(t, qn, int(exact_in.words[at + 3u]) - n));
}
