// SPDX-License-Identifier: Apache-2.0
// Anadido por DQ8 Native Recomp (2026-12-26). No procede de IronGS.
//
// M1b, "atributos enteros": los atributos de una primitiva como planos en coma fija. La CPU prepara los planos una vez por
// primitiva (Prepare*) y tanto la referencia (cpuref) como el sombreador (shaders/hw_exact.glsl) los evaluan en cada pixel con la
// misma aritmetica entera, modulo 2^32 o 2^64. El resultado no depende del interpolador, del divisor ni del redondeo de la GPU.
//
//   valor(px, py) = base + gx * (px - ax) + gy * (py - ay)
//
// Escalas: color y niebla, 22 bits de fraccion en 32 bits; Z y U/V, 24 bits en 64; S, T y Q, la potencia de dos que deja el mayor de
// la primitiva en [2^45, 2^46). El cociente S/Q se calcula exacto: la coma flotante de la GPU solo da una estimacion, que se corrige.
#pragma once

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstdint>

namespace coregs::exact {

constexpr std::uint32_t kWords = 44;
constexpr int kColourBits = 22;
constexpr int kWideBits = 24;
constexpr std::int32_t kTexelLimit = 1 << 20;  // 1/16 de texel; mas alla el resultado se satura

// Lo que ocupa cada campo en `Setup::words` (el sombreador usa los mismos numeros).
enum : std::uint32_t { kAx = 0, kAy = 1, kShiftS = 2, kShiftT = 3, kColour = 4, kFog = 16, kFst = 19, kZ = 20, kS = 26, kT = 32, kQ = 38 };

struct Setup {
    std::uint32_t words[kWords];
};

// Un vertice con lo que se interpola.
struct Corner {
    std::int32_t x4 = 0, y4 = 0;
    double rgba[4] = {};
    double fog = 0, z = 0;
    double s = 0, t = 0, q = 1;  // con FST, S y T son U y V (10.4) y Q no se usa
};

// Derivadas del parametro de cada vertice respecto a la posicion en pixeles, y su valor en el pixel de anclaje.
struct Basis {
    std::int32_t ax = 0, ay = 0;
    double gx1 = 0, gy1 = 0, at1 = 0;  // peso del segundo vertice
    double gx2 = 0, gy2 = 0, at2 = 0;  // peso del tercero
};

inline std::int64_t ToFixed(double v) {
    // floor(v + 1/2) sin llamar a la biblioteca: truncar y corregir. Desde 2^53 todo double es entero y no hay nada que corregir.
    v += 0.5;
    // Solo un triangulo degenerado de menos de un pixel llega aqui.
    if (!(v > -9.0e18 && v < 9.0e18)) return 0;
    const std::int64_t whole = static_cast<std::int64_t>(v);
    return whole - (static_cast<double>(whole) > v ? 1 : 0);
}

inline double Finite(double v) {
    if (v != v) return 0.0;
    return std::clamp(v, -static_cast<double>(FLT_MAX), static_cast<double>(FLT_MAX));
}

inline void Plane(const Basis &b, double v0, double v1, double v2, double unit, std::int64_t bias, std::int64_t out[3]) {
    const double d1 = v1 - v0, d2 = v2 - v0;
    if (d1 == 0.0 && d2 == 0.0) {  // constante: el mismo resultado, sin pendientes
        out[0] = ToFixed(v0 * unit) + bias;
        out[1] = out[2] = 0;
        return;
    }
    const double gx = (d1 * b.gx1 + d2 * b.gx2) * unit, gy = (d1 * b.gy1 + d2 * b.gy2) * unit;
    out[0] = ToFixed(v0 * unit + (d1 * b.at1 + d2 * b.at2) * unit) + bias;
    out[1] = ToFixed(gx);
    out[2] = ToFixed(gy);
}

inline void Put32(Setup &s, std::uint32_t at, const std::int64_t p[3]) {
    for (int i = 0; i < 3; ++i) s.words[at + i] = static_cast<std::uint32_t>(p[i]);
}
inline void Put64(Setup &s, std::uint32_t at, const std::int64_t p[3]) {
    for (int i = 0; i < 3; ++i) {
        s.words[at + 2 * i] = static_cast<std::uint32_t>(p[i]);
        s.words[at + 2 * i + 1] = static_cast<std::uint32_t>(static_cast<std::uint64_t>(p[i]) >> 32);
    }
}

// El exponente que deja el mayor de los tres en [2^45, 2^46).
inline int ScaleOf(double a, double b, double c) {
    const double most = std::max(std::max(std::fabs(a), std::fabs(b)), std::fabs(c));
    if (most == 0.0) return 0;
    const std::uint32_t exponent = static_cast<std::uint32_t>(std::bit_cast<std::uint64_t>(most) >> 52);
    if (exponent != 0 && exponent != 2047) return 46 - (static_cast<int>(exponent) - 1022);
    int k = 0;
    std::frexp(most, &k);
    return 46 - k;
}

// 2^e.
inline double PowerOfTwo(int e) {
    if (e >= -1022 && e <= 1023) return std::bit_cast<double>(static_cast<std::uint64_t>(e + 1023) << 52);
    return std::ldexp(1.0, e);
}

// Escribe en `s` las palabras de la primitiva (todas).
inline void PrepareInto(Setup &s, const Basis &b, const Corner &v0, const Corner &v1, const Corner &v2, bool fst, std::uint32_t log2W, std::uint32_t log2H) {
    s.words[kAx] = static_cast<std::uint32_t>(b.ax);
    s.words[kAy] = static_cast<std::uint32_t>(b.ay);
    std::int64_t p[3];
    // El sesgo cubre el redondeo de las pendientes en 2048 pixeles: un valor entero no baja nunca al anterior.
    constexpr std::int64_t kColourBias = 1 << 11, kWideBias = 1 << 12;
    constexpr double kColourUnit = 1 << kColourBits, kWideUnit = 1 << kWideBits;
    for (int c = 0; c < 4; ++c) {
        Plane(b, v0.rgba[c], v1.rgba[c], v2.rgba[c], kColourUnit, kColourBias, p);
        Put32(s, kColour + 3 * c, p);
    }
    Plane(b, v0.fog, v1.fog, v2.fog, kColourUnit, kColourBias, p);
    Put32(s, kFog, p);
    Plane(b, v0.z, v1.z, v2.z, kWideUnit, kWideBias, p);
    Put64(s, kZ, p);
    s.words[kFst] = fst ? 1u : 0u;
    if (fst) {
        Plane(b, v0.s, v1.s, v2.s, kWideUnit, kWideBias, p);
        Put64(s, kS, p);
        Plane(b, v0.t, v1.t, v2.t, kWideUnit, kWideBias, p);
        Put64(s, kT, p);
        s.words[kShiftS] = s.words[kShiftT] = 0;
        for (std::uint32_t i = kQ; i < kWords; ++i) s.words[i] = 0;
        return;
    }
    double q0 = Finite(v0.q), q1 = Finite(v1.q), q2 = Finite(v2.q);
    if (q0 == 0.0 && q1 == 0.0 && q2 == 0.0) q0 = q1 = q2 = 1.0;  // IN-310
    const int eq = ScaleOf(q0, q1, q2);
    Plane(b, q0, q1, q2, PowerOfTwo(eq), 0, p);
    Put64(s, kQ, p);
    const auto coordinate = [&](double a, double bb, double c, std::uint32_t log2, std::uint32_t at, std::uint32_t shiftAt) {
        a = Finite(a), bb = Finite(bb), c = Finite(c);
        const int e = a == 0.0 && bb == 0.0 && c == 0.0 ? eq : ScaleOf(a, bb, c);
        Plane(b, a, bb, c, PowerOfTwo(e), 0, p);
        Put64(s, at, p);
        s.words[shiftAt] = static_cast<std::uint32_t>(eq - e + static_cast<int>(log2) + 4);
    };
    coordinate(v0.s, v1.s, v2.s, log2W, kS, kShiftS);
    coordinate(v0.t, v1.t, v2.t, log2H, kT, kShiftT);
}

inline Setup Prepare(const Basis &b, const Corner &v0, const Corner &v1, const Corner &v2, bool fst, std::uint32_t log2W, std::uint32_t log2H) {
    Setup s;
    PrepareInto(s, b, v0, v1, v2, fst, log2W, log2H);
    return s;
}

// Triangulo: pesos baricentricos anclados en el pixel del primer vertice. Falso si no tiene area.
inline bool TriangleBasis(const Corner &a, const Corner &b, const Corner &c, Basis &out) {
    const std::int64_t bx = std::int64_t{b.x4} - a.x4, by = std::int64_t{b.y4} - a.y4;
    const std::int64_t cx = std::int64_t{c.x4} - a.x4, cy = std::int64_t{c.y4} - a.y4;
    const std::int64_t area = bx * cy - by * cx;
    if (area == 0) return false;
    const double inverse = static_cast<double>(area);
    out.ax = a.x4 >> 4;
    out.ay = a.y4 >> 4;
    const std::int64_t fx = a.x4 & 15, fy = a.y4 & 15;
    out.gx1 = static_cast<double>(16 * cy) / inverse;
    out.gy1 = static_cast<double>(-16 * cx) / inverse;
    out.at1 = static_cast<double>(cx * fy - cy * fx) / inverse;
    out.gx2 = static_cast<double>(-16 * by) / inverse;
    out.gy2 = static_cast<double>(16 * bx) / inverse;
    out.at2 = static_cast<double>(by * fx - bx * fy) / inverse;
    return true;
}

// Linea: el parametro es la proyeccion del pixel sobre el segmento entre los dos pixeles extremos.
inline Basis LineBasis(const Corner &a, const Corner &b, std::int32_t bias = 0) {  // bias: 8, el pixel mas cercano a cada extremo
    Basis out;
    out.ax = (a.x4 + bias) >> 4;
    out.ay = (a.y4 + bias) >> 4;
    const std::int64_t dx = std::int64_t{(b.x4 + bias) >> 4} - out.ax, dy = std::int64_t{(b.y4 + bias) >> 4} - out.ay;
    const std::int64_t length = dx * dx + dy * dy;
    if (length != 0) {
        out.gx1 = static_cast<double>(dx) / static_cast<double>(length);
        out.gy1 = static_cast<double>(dy) / static_cast<double>(length);
    }
    return out;
}

// Sprite: todo es del segundo vertice menos S/U, que varia en X, y T/V, en Y. Se pasa como tres esquinas.
inline Setup PrepareSprite(const Corner &a, const Corner &b, bool fst, std::uint32_t log2W, std::uint32_t log2H) {
    Basis base;
    base.ax = a.x4 >> 4;
    base.ay = a.y4 >> 4;
    const std::int32_t w = b.x4 - a.x4, h = b.y4 - a.y4;
    if (w != 0) base.gx1 = 16.0 / w, base.at1 = -static_cast<double>(a.x4 & 15) / w;
    if (h != 0) base.gy2 = 16.0 / h, base.at2 = -static_cast<double>(a.y4 & 15) / h;
    Corner first = b, right = b, below = b;
    first.s = below.s = a.s;
    first.t = right.t = a.t;
    return Prepare(base, first, right, below, fst, log2W, log2H);
}

// ---- Evaluacion (la del sombreador, paso a paso) -------------------------------------------------------------------------------

struct Pixel {
    std::int32_t rgba[4];
    std::int32_t fog;
    std::uint32_t z;
    std::int32_t uvs, uvt;  // 10.4
};

inline std::int32_t Eval32(const Setup &s, std::uint32_t at, std::int32_t dx, std::int32_t dy) {
    const std::uint32_t v = s.words[at] + s.words[at + 1] * static_cast<std::uint32_t>(dx) + s.words[at + 2] * static_cast<std::uint32_t>(dy);
    return std::clamp(static_cast<std::int32_t>(v) >> kColourBits, 0, 255);
}
inline std::int64_t Eval64(const Setup &s, std::uint32_t at, std::int32_t dx, std::int32_t dy) {
    const auto word = [&](std::uint32_t i) { return static_cast<std::uint64_t>(s.words[at + i]) | static_cast<std::uint64_t>(s.words[at + i + 1]) << 32; };
    return static_cast<std::int64_t>(word(0) + word(2) * static_cast<std::uint64_t>(std::int64_t{dx}) + word(4) * static_cast<std::uint64_t>(std::int64_t{dy}));
}

// floor(s / q * 2^shift), con q > 0, saturado a +-kTexelLimit.
inline std::int32_t Quotient(std::int64_t s, std::int64_t q, std::int32_t shift) {
    const int top = 63 - std::countl_zero(static_cast<std::uint64_t>(q));
    const int n = top - 28;
    const std::int64_t qn = n >= 0 ? q >> n : q << -n;  // [2^28, 2^29)
    const int m = shift - n;
    if (m <= 0) {
        s >>= std::min(-m, 63);
    } else {
        const std::uint64_t size = s < 0 ? 0u - static_cast<std::uint64_t>(s) : static_cast<std::uint64_t>(s);
        if (size != 0) {
            if (63 - std::countl_zero(size) + m >= 52) return s < 0 ? -kTexelLimit : kTexelLimit - 1;
            s = static_cast<std::int64_t>(static_cast<std::uint64_t>(s) << m);
        }
    }
    s += qn >> 10;  // 1/1024 de 1/16 de texel: cubre los truncamientos anteriores
    if (s >= qn << 20) return kTexelLimit - 1;
    if (s < -(qn << 20)) return -kTexelLimit;
    std::int64_t r = s / qn;
    if (r * qn > s) --r;
    return static_cast<std::int32_t>(r);
}

inline Pixel Evaluate(const Setup &s, std::int32_t px, std::int32_t py) {
    const std::int32_t dx = px - static_cast<std::int32_t>(s.words[kAx]), dy = py - static_cast<std::int32_t>(s.words[kAy]);
    Pixel out;
    for (std::uint32_t c = 0; c < 4; ++c) out.rgba[c] = Eval32(s, kColour + 3 * c, dx, dy);
    out.fog = Eval32(s, kFog, dx, dy);
    const std::int64_t z = Eval64(s, kZ, dx, dy);
    out.z = z < 0 ? 0u : (z >> 56) != 0 ? 0xFFFFFFFFu : static_cast<std::uint32_t>(z >> kWideBits);
    std::int64_t sv = Eval64(s, kS, dx, dy), tv = Eval64(s, kT, dx, dy);
    if (s.words[kFst] != 0) {
        out.uvs = static_cast<std::int32_t>(sv >> kWideBits);
        out.uvt = static_cast<std::int32_t>(tv >> kWideBits);
        return out;
    }
    std::int64_t q = Eval64(s, kQ, dx, dy);
    if (q < 0) q = -q, sv = -sv, tv = -tv;
    if (q == 0) q = 1;
    out.uvs = Quotient(sv, q, static_cast<std::int32_t>(s.words[kShiftS]));
    out.uvt = Quotient(tv, q, static_cast<std::int32_t>(s.words[kShiftT]));
    return out;
}

}  // namespace coregs::exact
