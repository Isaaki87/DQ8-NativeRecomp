// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Operaciones de los programas VU1 traducidos, más baratas y con los mismos bits que las de ps2::vuops. Entra delante de cada unidad
// (-include): lo declarado en `gen` tapa lo del runtime, que no se toca porque su huella es la identidad de los estados guardados.
// Prueba, contra las originales: tests/ee/vu1_rapido_test.cpp.
#pragma once
#include "ps2/vu_ops.hpp"

namespace gen {

using ps2::vuops::v4u, ps2::vuops::v4i, ps2::vuops::v4f;

// Resultado de una suma o un producto de operandos ya limitados: puede ser infinito o denormal, pero nunca NaN. Restar uno al patrón del infinito
// da el mayor finito, con su signo; y un denormal se queda en su signo.
PS2_VU_INLINE v4u vout(v4f f) {
    const v4u x = (v4u)f, a = x & 0x7FFFFFFFu;
    const v4u infinite = (v4u)(a == 0x7F800000u), normal = (v4u)((v4i)a > 0x007FFFFF);
    return (x + infinite) & (normal | 0x80000000u);
}
PS2_VU_INLINE v4u vaddn(v4u a, v4u b) { return vout((v4f)a + (v4f)b); }
PS2_VU_INLINE v4u vsubn(v4u a, v4u b) { return vout((v4f)a - (v4f)b); }
PS2_VU_INLINE v4u vmuln(v4u a, v4u b) { return vout((v4f)a * (v4f)b); }
PS2_VU_INLINE v4u vmaddn(v4u acc, v4u a, v4u b) { return vaddn(acc, vmuln(a, b)); }
PS2_VU_INLINE v4u vmsubn(v4u acc, v4u a, v4u b) { return vsubn(acc, vmuln(a, b)); }

// Orden de signo y magnitud: el de los enteros, al revés si los dos son negativos. Con dos iguales da lo mismo cuál se elija.
PS2_VU_INLINE v4u pick(v4u a, v4u b, v4i first) {
    const v4u m = (v4u)(first >> 31);
    return (a & m) | (b & ~m);
}
PS2_VU_INLINE v4u vmax(v4u a, v4u b) { return pick(a, b, (v4i)((v4u)((v4i)a > (v4i)b) ^ (a & b))); }
PS2_VU_INLINE v4u vmin(v4u a, v4u b) { return pick(b, a, (v4i)((v4u)((v4i)a > (v4i)b) ^ (a & b))); }

// Fuera de rango, la conversión del procesador da 0x80000000: es lo que toca por abajo, y su complemento por arriba. vfix ya ha quitado los NaN.
PS2_VU_INLINE v4u vftoi(v4u x, int fraction) {
    const v4f f = (v4f)ps2::vuops::vfix(x) * static_cast<float>(1u << fraction);
    return (v4u)__builtin_ia32_cvttps2dq(f) ^ (v4u)(f >= 2147483648.0f);
}

// Cada coordenada contra |w|, todas a la vez. El límite nunca baja del mayor denormal: así cuentan como cero sin tener que limpiarlos.
PS2_VU_INLINE std::uint32_t clip_value(const ps2::Vu0Regs &r, const ps2::Reg128 &s, std::uint32_t w) {
    const std::uint32_t a = w & 0x7FFFFFFFu, limit = a > 0x007FFFFFu ? a : 0x007FFFFFu;
    const v4u x = ps2::vuops::vload(s);
    const v4u out = (v4u)((v4i)(x & 0x7FFFFFFFu) > (v4i)ps2::vuops::vsplat(limit)), below = (v4u)((v4i)x >> 31);
    const v4u bits = out & ((v4u{1u, 4u, 16u, 0u} & ~below) | (v4u{2u, 8u, 32u, 0u} & below));
    return ((r.clip << 6) | __builtin_reduce_or(bits)) & 0xFFFFFFu;
}

// Indicadores de un resultado ya limitado: el cero y el signo de cada componente, con x en el bit alto.
PS2_VU_INLINE std::uint32_t mac_bits(v4u x, unsigned dest) {
    const v4f back = (v4f)__builtin_shufflevector(x, x, 3, 2, 1, 0);
    const unsigned zero = static_cast<unsigned>(__builtin_ia32_movmskps((v4f)(back == v4f{}))), sign = static_cast<unsigned>(__builtin_ia32_movmskps(back));
    return (zero & dest) | (sign & dest) << 4;
}
PS2_VU_INLINE void vflags(ps2::Vu0Regs &r, v4u x, unsigned dest) {
    r.mac = mac_bits(x, dest);
    const std::uint32_t now = (r.mac & 0xFu ? 1u : 0u) | (r.mac & 0xF0u ? 2u : 0u);
    r.status = (r.status & 0xFF0u) | now | now << 6;
}

// DIV con los dos operandos normales y el cociente en rango: el cociente en doble, cortado a 24 bits. Lo demás, por el camino de siempre.
PS2_VU_INLINE void divide(ps2::Vu0Regs &r, std::uint32_t a, std::uint32_t b) {
    if (__builtin_expect((a << 1) - 0x01000000u < 0xFE000000u && (b << 1) - 0x01000000u < 0xFE000000u, 1)) {
        const std::uint64_t bits = __builtin_bit_cast(std::uint64_t, static_cast<double>(__builtin_bit_cast(float, a)) / static_cast<double>(__builtin_bit_cast(float, b)));
        const std::uint32_t e = static_cast<std::uint32_t>(bits >> 52) & 0x7FFu;
        if (__builtin_expect(e - 897u < 254u, 1)) {
            r.q = (static_cast<std::uint32_t>(bits >> 32) & 0x80000000u) | ((e - 896u) << 23) | (static_cast<std::uint32_t>(bits >> 29) & 0x7FFFFFu);
            r.status &= ~0x30u;
            return;
        }
    }
    ps2::vu::div(r, a, b);
}

// Indicadores MAC y STATUS. A add() solo llegan resultados de vout(), ya limitados: sin desbordamiento, infinitos, NaN ni denormales. Un cero
// lo es para la comparación, y el signo se acumula en bruto.
struct LazyFlags {
    v4u zero{}, sign{}, last{};
    std::uint32_t dest = 0;
    bool pending = false;

    PS2_VU_INLINE void add(v4u x, unsigned d) {
        const v4u lanes = {d & 8u ? ~0u : 0u, d & 4u ? ~0u : 0u, d & 2u ? ~0u : 0u, d & 1u ? ~0u : 0u};
        zero |= (v4u)((v4f)x == v4f{}) & lanes;
        sign |= x & lanes;
        last = x, dest = d, pending = true;
    }
    PS2_VU_INLINE void flush(ps2::Vu0Regs &r) {
        if (!pending) return;
        pending = false;
        vflags(r, last, dest);
        r.status |= ((__builtin_reduce_or(zero) ? 1u : 0u) | (__builtin_reduce_or(sign) >> 31 ? 2u : 0u)) << 6;
        zero = sign = v4u{};
    }
};


// Las últimas escrituras de unos indicadores, de la más nueva a la más vieja. Cuál ve cada lectura lo decide el traductor.
struct FlagHistory {
    std::uint32_t v[4];
    PS2_VU_INLINE void set(std::uint32_t now) { v[3] = v[2], v[2] = v[1], v[1] = v[0], v[0] = now; }
    template <int n> PS2_VU_INLINE std::uint32_t get() const { return v[n]; }
};


// Cada programa va dos veces. La versión exacta es la referencia. La esperanzada no acota los resultados ni acumula los indicadores que ya están
// puestos, y vale lo mismo mientras el procesador no avise de desbordamiento o de resultado demasiado pequeño. Si avisa, se deshace y se repite con la exacta.
PS2_VU_INLINE v4u haddn(v4u a, v4u b) { return (v4u)((v4f)a + (v4f)b); }
PS2_VU_INLINE v4u hsubn(v4u a, v4u b) { return (v4u)((v4f)a - (v4f)b); }
PS2_VU_INLINE v4u hmuln(v4u a, v4u b) { return (v4u)((v4f)a * (v4f)b); }
PS2_VU_INLINE v4u hmaddn(v4u acc, v4u a, v4u b) { return haddn(acc, hmuln(a, b)); }
PS2_VU_INLINE v4u hmsubn(v4u acc, v4u a, v4u b) { return hsubn(acc, hmuln(a, b)); }

// Solo cuenta el último resultado: run() ha comprobado que los bits acumulados de cero y de signo ya están puestos.
struct LastFlags {
    v4u last{};
    std::uint32_t dest = 0;
    bool pending = false;
    PS2_VU_INLINE void add(v4u x, unsigned d) { last = x, dest = d, pending = true; }
    PS2_VU_INLINE void flush(ps2::Vu0Regs &r) {
        if (!pending) return;
        pending = false;
        vflags(r, last, dest);
    }
};

constexpr std::int32_t kEnded = -1, kSpoiled = -2;
constexpr unsigned kSpoiledBits = 0x18, kFlushToZero = 0x8000, kExceptionBits = 0x3F, kKept = 2048;
// Lo que había en la memoria del VU1 antes de cada escritura.
struct Undo {
    alignas(16) v4u old[kKept];
    std::uint16_t at[kKept];
    unsigned count, kicks, control;
};
inline Undo g_undo;
inline unsigned g_already_kicked = 0;

// Lleno, se queda con la primera copia de cada sitio, que es la que vale: nunca son más de 1024.
__attribute__((noinline, cold)) static inline unsigned compact(unsigned n) {
    std::uint64_t seen[16] = {};
    unsigned m = 0;
    for (unsigned i = 0; i < n; ++i) {
        const std::uint16_t a = g_undo.at[i];
        if (seen[a >> 6] >> (a & 63) & 1) continue;
        seen[a >> 6] |= 1ull << (a & 63);
        g_undo.old[m] = g_undo.old[i], g_undo.at[m++] = a;
    }
    return m;
}
PS2_VU_INLINE void keep(const std::uint8_t *mem, const std::uint8_t *q, unsigned &n) {
    if (__builtin_expect(n == kKept, 0)) n = compact(n);
    __builtin_memcpy(&g_undo.old[n], q, 16);
    g_undo.at[n++] = static_cast<std::uint16_t>((q - mem) >> 4);
}
PS2_VU_INLINE std::int32_t leave(std::int32_t next, unsigned n) { return g_undo.count = n, next; }

// Lo que sale hacia la gráfica no se puede deshacer: antes se comprueba lo hecho hasta aquí.
__attribute__((noinline)) static inline bool hopeful_kick(std::uint32_t address, unsigned n) {
    g_undo.count = n;
    const unsigned now = __builtin_ia32_stmxcsr();
    if (now & kSpoiledBits) return false;
    __builtin_ia32_ldmxcsr(g_undo.control);
    ps2::vu::kick(1, address);
    __builtin_ia32_ldmxcsr(now);
    ++g_undo.kicks;
    return true;
}
// Al repetir, los envíos que ya salieron no salen otra vez.
PS2_VU_INLINE void exact_kick(std::uint32_t address) {
    if (__builtin_expect(g_already_kicked != 0, 0)) --g_already_kicked;
    else ps2::vu::kick(1, address);
}

// Un programa que se estropea a menudo va directo a la versión exacta, y de vez en cuando vuelve a probar.
struct Luck {
    int credit = 4, rest = 0;
    bool good() { return credit > 0 || (--rest < 0); }
    void hit() { credit = credit < 8 ? credit + 1 : 8; }
    void miss() {
        credit = credit > 4 ? credit - 4 : 0;
        if (!credit) rest = 64;
    }
};

__attribute__((noinline)) static inline void run(ps2::Vu0Regs &out, std::uint8_t *mem, Luck &luck, std::int32_t (*hopeful)(ps2::Vu0Regs &, std::uint8_t *),
                                          void (*exact)(ps2::Vu0Regs &, std::uint8_t *)) {
    if ((out.status & 0xC0u) != 0xC0u || !ps2::vu::flags_used(1) || !luck.good()) return exact(out, mem);
    static constinit ps2::Vu0Regs before{};  // constinit: sin guardián de arranque, que el kit no trae
    __builtin_memcpy_inline(&before, &out, sizeof before);
    g_undo.count = g_undo.kicks = 0;
    g_undo.control = __builtin_ia32_stmxcsr();
    __builtin_ia32_ldmxcsr((g_undo.control & ~kExceptionBits) | kFlushToZero);
    const std::int32_t next = hopeful(out, mem);
    const bool spoiled = next == kSpoiled || (__builtin_ia32_stmxcsr() & kSpoiledBits);
    __builtin_ia32_ldmxcsr(g_undo.control);
    if (__builtin_expect(spoiled, 0)) {
        for (unsigned i = g_undo.count; i-- > 0;) __builtin_memcpy(mem + g_undo.at[i] * 16u, &g_undo.old[i], 16);
        out = before;
        luck.miss();
        g_already_kicked = g_undo.kicks;
        return exact(out, mem);
    }
    luck.hit();
    if (next >= 0) ps2::vu::interpret(1, static_cast<std::uint32_t>(next));
}

}
