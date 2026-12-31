// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Las operaciones de src/ee/kit/vu1_rapido.hpp contra las del runtime: los mismos bits con valores al azar y con los que dan problemas.
#define gen gen_prueba
#include "ee/kit/vu1_rapido.hpp"

#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

using namespace ps2::vuops;

static std::vector<std::uint64_t> g_kicks;  // dirección y contenido de lo enviado
static std::uint8_t *g_mem;
static std::int64_t g_next;
namespace ps2::vu {
void kick(int, std::uint32_t a) {
    std::uint64_t v;
    std::memcpy(&v, g_mem + (a & 1023u) * 16u, 8);
    g_kicks.push_back(v * 1021u + a);
}
void interpret(int, std::uint32_t pc) { g_next = pc; }
bool flags_used(int) { return true; }
std::uint32_t top(int) { return 0; }
std::uint32_t itop(int) { return 0; }
}

// Un programa como los traducidos: acumula sobre la memoria, la pisa, envía a mitad y sigue. Con kKept escrituras de sobra.
#define PROGRAMA(MADD, KEEP, KICK, FLAGS)                                                                      \
    v4u acc = vfix(vload(out.acc)), m = vfix(vload(out.vf[1]));                                                \
    FLAGS lz;                                                                                                  \
    for (unsigned i = 0; i < 3000; ++i) {                                                                      \
        std::uint8_t *q = qword(mem, i * 7u);                                                                  \
        v4u x;                                                                                                 \
        std::memcpy(&x, q, 16);                                                                                \
        acc = MADD(acc, vfix(x), m);                                                                           \
        lz.add(acc, 15u);                                                                                      \
        KEEP;                                                                                                  \
        std::memcpy(q, &acc, 16);                                                                              \
        if (i % 1000u == 500u) { KICK; }                                                                       \
    }                                                                                                          \
    lz.flush(out);                                                                                             \
    vstore(out.acc, acc);
static void exact(ps2::Vu0Regs &out, std::uint8_t *mem) {
    PROGRAMA(gen::vmaddn, , gen::exact_kick(i * 7u), gen::LazyFlags)
    ps2::vu::interpret(1, 64u);
}
static __attribute__((noinline)) std::int32_t hopeful(ps2::Vu0Regs &out, std::uint8_t *mem) {
    unsigned kept = 0;
    PROGRAMA(gen::hmaddn, gen::keep(mem, q, kept), if (!gen::hopeful_kick(i * 7u, kept)) return gen::kSpoiled, gen::LastFlags)
    return gen::leave(64, kept);
}

int main(int argc, char **argv) {
    const bool inject = argc > 1 && !std::strcmp(argv[1], "--inyectar");
    const std::uint32_t edge[] = {0, 0x80000000u, 1, 0x80000001u, 0x007FFFFFu, 0x807FFFFFu, 0x00800000u, 0x80800000u, 0x3F800000u, 0xBF800000u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x7F800000u, 0xFF800000u, 0x7FFFFFFFu, 0xFFFFFFFFu, 0x7FC00000u};
    std::mt19937 rng(20261229);
    std::uint64_t runs = 0, bad = 0;
    for (int n = 0; n < 2'000'000; ++n) {
        ps2::vuops::LazyFlags a;
        gen::LazyFlags b;
        ps2::Vu0Regs ra{}, rb{};
        ra.status = rb.status = rng() & 0xFFFu, ra.mac = rb.mac = rng() & 0xFFFFu;
        for (unsigned round = 0; round < 2; ++round) {
            for (unsigned k = rng() % 6; k; --k) {
                v4u x;
                for (int i = 0; i < 4; ++i) x[i] = rng() % 3 ? static_cast<std::uint32_t>(rng()) : edge[rng() % std::size(edge)];
                const v4u v = vfix(x);  // lo que hace vout() con el resultado de cada cuenta
                const unsigned dest = rng() & 15u;
                a.add(v, dest), b.add(inject && n == 1000 ? v ^ 0x80000000u : v, dest);
            }
            a.flush(ra), b.flush(rb);
            ++runs, bad += ra.mac != rb.mac || ra.status != rb.status;
        }
        v4u x, y;
        for (int i = 0; i < 4; ++i) {
            x[i] = rng() % 3 ? static_cast<std::uint32_t>(rng()) : edge[rng() % std::size(edge)];
            y[i] = rng() % 4 ? rng() % 2 ? static_cast<std::uint32_t>(rng()) : edge[rng() % std::size(edge)] : x[i] ^ (rng() % 2 ? 0x80000000u : rng() % 3);
        }
        const auto same = [&](v4u p, v4u q) { ++runs, bad += std::memcmp(&p, &q, 16) != 0; };
        same(ps2::vuops::vmax(x, y), gen::vmax(x, y));
        same(ps2::vuops::vmin(x, y), gen::vmin(x, y));
        const int fraction[] = {0, 4, 12, 15};
        same(ps2::vuops::vftoi(x, fraction[n & 3]), gen::vftoi(x, fraction[n & 3]));
        ps2::Reg128 q;
        ps2::vuops::vstore(q, x);
        for (int i = 0; i < 4; ++i) ++runs, bad += ps2::vuops::clip_value(ra, q, y[i]) != gen::clip_value(ra, q, y[i]);
    }
    const auto differ = [&](v4u p, v4u q) { ++runs, bad += std::memcmp(&p, &q, 16) != 0; };
    // El acotado con enteros, con todos los valores que no son NaN.
    v4u all = {0, 1, 2, 3}, wrong{};
    for (std::uint32_t n = 0; n < 0x40000000u; ++n, all += 4u) {
        const v4u number = (v4u)((all & 0x7FFFFFFFu) <= 0x7F800000u);
        wrong |= (gen::vout((v4f)all) ^ vfix(all)) & number;
    }
    differ(wrong, v4u{});
    // Sin aviso del procesador, las cuentas sin acotar valen lo mismo que las exactas. Exponentes en los dos extremos para que avise a menudo.
    const unsigned control = __builtin_ia32_stmxcsr();
    std::uint64_t quiet = 0;
    for (int n = 0; n < 8'000'000; ++n) {
        v4u v[3];
        for (v4u &x : v) {
            for (int i = 0; i < 4; ++i) {
                const std::uint32_t r = static_cast<std::uint32_t>(rng()), e = n % 3 == 0 ? 56u + (r >> 8) % 16u : n % 3 == 1 ? 1u + (r >> 8) % 30u : 185u + (r >> 8) % 70u;
                x[i] = (r & 0x807FFFFFu & (r & 0x100000u ? ~0u : 0xFFF00000u)) | (e << 23);
            }
            x = vfix(x);
        }
        __builtin_ia32_ldmxcsr(0x9F80u);
        const v4u s = gen::haddn(v[0], v[1]), d = gen::hsubn(v[0], v[1]), p = gen::hmuln(v[0], v[1]), a = gen::hmaddn(v[2], v[0], v[1]), b = gen::hmsubn(v[2], v[0], v[1]);
        asm volatile("" : : "x"(s), "x"(d), "x"(p), "x"(a), "x"(b));  // las cuentas, antes de mirar el aviso
        const bool spoiled = __builtin_ia32_stmxcsr() & gen::kSpoiledBits;
        __builtin_ia32_ldmxcsr(control);
        if (spoiled) continue;
        ++quiet;
        differ(s, ps2::vuops::vaddn(v[0], v[1])), differ(d, ps2::vuops::vsubn(v[0], v[1])), differ(p, ps2::vuops::vmuln(v[0], v[1]));
        differ(a, ps2::vuops::vmaddn(v[2], v[0], v[1])), differ(b, ps2::vuops::vmsubn(v[2], v[0], v[1]));
    }
    if (quiet < 100'000 || quiet > 7'900'000) ++bad;  // una prueba que no pisa los dos casos no prueba nada
    // La división.
    for (int n = 0; n < 8'000'000; ++n) {
        const std::uint32_t a = n % 8 ? static_cast<std::uint32_t>(rng()) : edge[rng() % std::size(edge)], b = n % 7 ? static_cast<std::uint32_t>(rng()) : edge[rng() % std::size(edge)];
        ps2::Vu0Regs x{}, y{};
        x.status = y.status = static_cast<std::uint32_t>(rng()) & 0xFFFu;
        ps2::vu::div(x, a, b), gen::divide(y, a, b);
        ++runs, bad += x.q != y.q || x.status != y.status;
    }
    // Deshacer y repetir: con números tranquilos, con desbordamiento antes del primer envío, entre dos y después del último.
    unsigned undone = 0;
    for (int n = 0; n < 400; ++n) {
        alignas(16) static std::uint8_t one[16384], two[16384];
        for (unsigned i = 0; i < 4096; ++i) {
            const std::uint32_t v = 0x3F000000u | (static_cast<std::uint32_t>(rng()) & 0x80FFFFFFu);
            std::memcpy(one + i * 4, &v, 4);
        }
        if (n % 4) {
            const std::uint32_t big = 0x7F7FFFFFu, at = static_cast<std::uint32_t>(rng()) % 1024u;
            for (unsigned i = 0; i < 4; ++i) std::memcpy(one + at * 16 + i * 4, &big, 4);
        }
        std::memcpy(two, one, sizeof one);
        ps2::Vu0Regs x{}, y{};
        for (int i = 0; i < 4; ++i) x.vf[1].w[i] = n % 4 ? 0x40000000u : 0x3F000000u, x.acc.w[i] = 0x3F800000u;
        x.status = 0xC0u, y = x;
        g_kicks.clear(), g_next = -1, g_mem = one;
        exact(x, one);
        const auto kicks = g_kicks;
        g_kicks.clear(), g_next = -1, g_mem = two;
        gen::Luck luck;
        gen::run(y, two, luck, &hopeful, &exact);
        undone += luck.credit < 4;
        ++runs, bad += std::memcmp(&x, &y, sizeof x) != 0 || std::memcmp(one, two, sizeof one) != 0 || kicks != g_kicks || g_next != 64 || __builtin_ia32_stmxcsr() >> 6 != control >> 6;
    }
    if (undone < 100 || undone > 300) ++bad;
    std::printf("sin aviso=%llu deshechas=%u\n", static_cast<unsigned long long>(quiet), undone);
    std::printf("tandas=%llu distintas=%llu\n", static_cast<unsigned long long>(runs), static_cast<unsigned long long>(bad));
    return inject ? bad == 0 : bad != 0;
}
