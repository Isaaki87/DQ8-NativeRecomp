// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// La SPU2 del runtime frente a lo que dice la documentación del hardware (psx-spx), con sonidos sintéticos: ningún dato del juego.
#include "iop/hw.hpp"
#include "iop/iop.hpp"
#include "iop/spu2.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numbers>
#include <vector>

namespace spu2 = ps2::iop::spu2;

namespace {
constexpr std::uint32_t kCore1 = 0x1F900400u, kMaster1 = 0x1F900760u + 0x28, kSample = 0x5000;
int failures = 0;
std::vector<std::int16_t> heard;  // izquierdo

void check(bool ok, const char *what) {
    std::printf("%s  %s\n", ok ? "bien " : "FALLO", what);
    failures += !ok;
}

void play(std::uint32_t samples) { ps2::iop::run(samples * 6144ull); }  // 294.912 MHz / 48 kHz
std::uint32_t envelope() { return spu2::read(kCore1 + 0xA, 2); }

void start(std::uint32_t pitch, std::uint32_t adsr1, std::uint32_t adsr2) {
    std::vector<std::uint16_t> keep(spu2::ram() + kSample, spu2::ram() + kSample + 0x8000);
    ps2::iop::reset();
    spu2::reset();
    std::copy(keep.begin(), keep.end(), spu2::ram() + kSample);
    heard.clear();
    spu2::set_sink([](const std::int16_t *s, std::size_t n) { for (std::size_t i = 0; i < n; ++i) heard.push_back(s[i * 2]); });
    const auto w = [](std::uint32_t at, std::uint32_t v) { spu2::write(at, v, 2); };
    w(kCore1 + 0, 0x3FFF), w(kCore1 + 2, 0x3FFF), w(kCore1 + 4, pitch), w(kCore1 + 6, adsr1), w(kCore1 + 8, adsr2);
    w(kCore1 + 0x1C0, kSample >> 16), w(kCore1 + 0x1C2, kSample & 0xFFFF);
    w(kCore1 + 0x188, 1), w(kCore1 + 0x190, 1), w(kCore1 + 0x198, 0xFFF), w(kMaster1, 0x3FFF), w(kMaster1 + 2, 0x3FFF);
    w(kCore1 + 0x1A0, 1);
}

constexpr std::uint32_t kInstant = 0x00FF, kHold = 0x1FC0;  // ataque inmediato y el decaimiento mas lento, que no llega a dar un paso; sostenido que no cambia nunca

// Bloques ADPCM sin predictor; valor: de -8 a 7 por muestra.
template <typename F> void sound(std::uint32_t blocks, bool loop, F value, unsigned shift = 0) {
    for (std::uint32_t b = 0; b < blocks; ++b) {
        std::uint16_t *w = spu2::ram() + kSample + b * 8;
        const unsigned flags = (b + 1 == blocks ? 1 : 0) | (loop ? 2 : 0) | (loop && !b ? 4 : 0);
        w[0] = static_cast<std::uint16_t>(flags << 8 | shift);
        for (unsigned i = 0; i < 7; ++i) {
            unsigned v = 0;
            for (unsigned k = 0; k < 4; ++k) v |= (static_cast<unsigned>(value(b * 28 + i * 4 + k)) & 15u) << (4 * k);
            w[1 + i] = static_cast<std::uint16_t>(v);
        }
    }
}

// Muestras hasta que la envolvente cruza un nivel; -1 si no llega.
int until(bool rising, std::uint32_t level, int limit) {
    for (int n = 0; n < limit; n += 32) {
        play(32);
        if (rising ? envelope() >= level : envelope() <= level) return n + 32;
    }
    return -1;
}
bool near(int got, int want) {
    std::printf("  %d muestras; se esperaban %d\n", got, want);
    return std::abs(got - want) <= 160;  // se mira cada 32 y la voz tarda unas pocas en arrancar
}
}

int main() {
    ps2::iop::reset();
    {  // un impulso, leído 256 veces más despacio que una muestra por muestra
        sound(8, false, [](std::uint32_t n) { return n == 20 ? 7 : 0; });
        start(0x0080, kInstant, kHold);
        play(2048);
        int peak = 0, first = -1, last = 0;
        double sum = 0;
        for (int i = 0; i < static_cast<int>(heard.size()); ++i) {
            sum += heard[i];
            if (heard[i] > heard[peak]) peak = i;
            if (heard[i] > 8) first = first < 0 ? i : first, last = i;
        }
        std::printf("impulso: maximo %d en %d, de %d a %d, suma %.0f\n", heard[peak], peak, first, last, sum / 32);
        check(std::abs(heard[peak] - 28672 * 0x59B3 / 0x8000) < 12, "la interpolacion de 4 puntos deja un impulso en 0,70");
        check(last - first > 90 && last - first < 128, "el impulso ocupa menos de cuatro muestras, como la tabla del hardware");
        bool even = true;
        for (int k = 1; k < 50; ++k) even &= std::abs(heard[peak - k] - heard[peak + 1 + k]) < 700 || std::abs(heard[peak - k] - heard[peak + k]) < 700;
        check(even, "la respuesta es simetrica");
        check(std::abs(sum / 32 / 28672 - 1) < 0.01, "conserva el volumen");
    }
    {  // un tono: 28 muestras por vuelta a 1,5 veces la velocidad son 2571,4 Hz
        sound(1, true, [](std::uint32_t n) { return static_cast<int>(std::lround(6 * std::sin(2 * std::numbers::pi * n / 28))); });
        start(0x1800, kInstant, kHold);
        play(48000);
        int cycles = 0;
        for (std::size_t i = 1; i < heard.size(); ++i) cycles += heard[i - 1] < 0 && heard[i] >= 0;
        std::printf("tono: %d vueltas en un segundo\n", cycles);
        check(std::abs(cycles - 2571) <= 2, "frecuencia exacta");
        check(heard.size() <= 48000 && heard.size() >= 48000 - 64, "48000 muestras por segundo de consola");
    }
    sound(1, true, [](std::uint32_t) { return 7; });
    const auto attack = [](std::uint32_t rate, bool exponential) { return (exponential ? 0x8000u : 0u) | rate << 8 | 0xFFu; };
    start(0x1000, attack(13 << 2, false), kHold);
    check(near(until(true, 0x7FFF, 40000), 4682 * 4), "ataque lineal: +7 cada 4 muestras");
    start(0x1000, attack(13 << 2, true), kHold);
    check(near(until(true, 0x7FFF, 60000), 3511 * 4 + 1171 * 16), "ataque exponencial: cuatro veces mas lento desde 0x6000");
    start(0x1000, attack(10 << 2 | 1, true), kHold);
    // 6 << 1 = 12 por muestra hasta 0x6000 y luego la mitad de paso la mitad de veces
    check(near(until(true, 0x7FFF, 60000), 2049 + 1365 * 2), "ataque exponencial en la velocidad 10, que reparte la reduccion");
    start(0x1000, attack(0x7F, false), kHold);
    play(48000);
    check(envelope() == 0, "la velocidad 0x7F no avanza nunca");

    const auto released = [](std::uint32_t adsr2, std::uint32_t level, int limit) {
        start(0x1000, kInstant, adsr2);
        play(4800);
        check(envelope() == 0x7FFF, "sostenido estable");
        spu2::write(kCore1 + 0x1A4, 1, 2);
        return until(false, level, limit);
    };
    check(near(released(kHold | 13, 0x4000, 40000), 2048 * 4), "caida lineal: -8 cada 4 muestras");
    double level = 32767;
    int steps = 0;
    for (; level > 0x1000; ++steps) level -= std::ceil(8 * level / 32768);
    check(near(released(kHold | 0x20 | 13, 0x1000, 200000), steps * 4), "caida exponencial: proporcional al nivel");
    check(released(kHold | 0x20 | 13, 0, 400000) > 0, "la caida exponencial llega al silencio");
    check(released(kHold | 0x1F, 0x7FFE, 48000) == -1, "la caida 0x1F no avanza nunca");
    {
        start(0x1000, kInstant, kHold);
        spu2::write(kCore1 + 0x184, 1, 2);
        play(320);
        const auto u = spu2::use();
        check(u.noise >= 256 && u.noise <= 320 && u.pitch_modulation == 0 && u.key_ons == 1, "avisa si se pide ruido, que no esta emulado");
    }
    {  // la direccion del DMA avanza con lo que toma la SPU2: por ella sabe el juego que parte de su sonido puede reescribir
        start(0x1000, kInstant, kHold);
        const auto io = [](std::uint32_t at, std::uint32_t v) { ps2::iop::hw::write(at, v, 4); };
        const auto where = [] { return ps2::iop::hw::read(0x1F8010C0u, 4) & 0xFFFFFFu; };
        constexpr std::uint32_t kFrom = 0x100000, kBytes = 0x3000;
        spu2::write(0x1F9001B0u, 1, 2);
        io(0x1F8010C0u, kFrom), io(0x1F8010C4u, kBytes / 64 << 16 | 16), io(0x1F8010C8u, 0x01000201u);
        check(where() == kFrom + 2048, "al empezar, el DMA ya ha entregado los dos primeros bloques");
        play(1024);
        check(std::abs(static_cast<int>(where() - kFrom) - (2048 + 1024 * 4)) <= 1024, "la direccion del DMA sigue a la reproduccion");
        play(4096);
        check(where() == kFrom + kBytes, "al terminar, la direccion queda al final");
        spu2::write(0x1F9001B0u, 0, 2);
    }
    return failures ? 1 : 0;
}
