// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// EchoAudio con relojes inventados: el juego entrega 960 muestras por campo y la tarjeta pide 480 cada 10 ms de los suyos.
// --sin-correccion quita el ajuste entre relojes: la prueba tiene que fallar.
#include "audio/echo.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <vector>

using namespace alchemy::audio;

namespace {
int failures = 0;
double correction = 0.005;

void check(bool ok, const char *what) {
    std::printf("%s  %s\n", ok ? "bien " : "FALLO", what);
    failures += !ok;
}

struct Run {
    std::vector<float> out;  // canal izquierdo, los últimos `keep` segundos
    EchoStats stats, minute;  // al final y tras el primer minuto
    double lowest = 1e9, highest = 0, step = 0;
};

// late(n): retraso en segundos con el que llega el campo n.
template <typename Late>
Run play(double seconds, double card_ppm, double hz, double keep, Late late) {
    EchoStream echo(kRate * 60 / 1000, correction);
    Run r;
    std::vector<std::int16_t> field(kFieldFrames * 2);
    std::vector<float> block(480 * 2);
    std::uint64_t n = 0, sample = 0;
    const double tick = 0.01 / (1 + card_ppm * 1e-6);
    float last = 0;
    for (std::uint64_t k = 0;; ++k) {
        const double now = static_cast<double>(k) * tick;
        if (now >= seconds) break;
        for (; static_cast<double>(n) * 0.02 + late(n) <= now; ++n) {
            for (std::uint32_t i = 0; i < kFieldFrames; ++i, ++sample)
                field[i * 2] = field[i * 2 + 1] = static_cast<std::int16_t>(std::lround(16000 * std::sin(2 * std::numbers::pi * std::fmod(hz * static_cast<double>(sample) / kRate, 1.0))));
            echo.push(field.data(), kFieldFrames);
        }
        echo.pull(block.data(), 480);
        for (int i = 0; i < 480; ++i) {
            r.step = std::max(r.step, static_cast<double>(std::abs(block[i * 2] - last))), last = block[i * 2];
            if (now >= seconds - keep) r.out.push_back(last);
        }
        if (now < 60) r.minute = echo.stats();
        if (now > 5) {
            const double q = echo.stats().queued;
            r.lowest = std::min(r.lowest, q), r.highest = std::max(r.highest, q);
        }
    }
    r.stats = echo.stats();
    return r;
}

// Energía que no es la sinusoide que mejor encaja cerca de `hz`, en dB; devuelve también su frecuencia.
double noise_db(const std::vector<float> &x, double &hz) {
    const auto fit = [&](double f, double *residual) {
        double cc = 0, ss = 0, cs = 0, xc = 0, xs = 0, xx = 0;
        for (std::size_t i = 0; i < x.size(); ++i) {
            const double a = 2 * std::numbers::pi * f * static_cast<double>(i) / kRate, c = std::cos(a), s = std::sin(a);
            cc += c * c, ss += s * s, cs += c * s, xc += x[i] * c, xs += x[i] * s, xx += static_cast<double>(x[i]) * x[i];
        }
        const double d = cc * ss - cs * cs, a = (xc * ss - xs * cs) / d, b = (xs * cc - xc * cs) / d, power = a * xc + b * xs;
        if (residual) *residual = 10 * std::log10((xx - power) / power);
        return power;
    };
    double lo = hz * 0.998, hi = hz * 1.002;
    for (int i = 0; i < 40; ++i) {
        const double a = lo + (hi - lo) / 3, b = hi - (hi - lo) / 3;
        (fit(a, nullptr) < fit(b, nullptr) ? lo : hi) = fit(a, nullptr) < fit(b, nullptr) ? a : b;
    }
    hz = (lo + hi) / 2;
    double r = 0;
    (void)fit(hz, &r);
    return r;
}
}

int main(int argc, char **argv) {
    if (argc > 1 && !std::strcmp(argv[1], "--sin-correccion")) correction = 0;
    const auto on_time = [](std::uint64_t) { return 0.0; };
    // Diez minutos con la tarjeta 500 ppm deprisa o despacio, bastante peor que una real: 300 ms de deriva si no se corrige.
    for (const double ppm : {500.0, -500.0}) {
        const Run r = play(600, ppm, 1000, 0.05, on_time);
        std::printf("deriva %+.0f ppm: vacios=%llu recortes=%llu cola=%.1f..%.1f ms correccion=%.0f ppm\n", ppm, static_cast<unsigned long long>(r.stats.underruns), static_cast<unsigned long long>(r.stats.skips), r.lowest / 48, r.highest / 48,
                    (r.stats.ratio - 1) * 1e6);
        check(!r.stats.underruns && !r.stats.skips, "sin cortes durante diez minutos");
        check(r.lowest > 0.7 * 2880 && r.highest < 1.3 * 2880, "la cola se mantiene cerca de su objetivo");
        double hz = 1000;
        const double noise = noise_db(r.out, hz);
        std::printf("  tono de 1000 Hz: sale a %.3f Hz, ruido %.1f dB\n", hz, noise);
        // La corrección oscila despacio, porque los campos y las peticiones de la tarjeta se van desfasando. El oído distingue unas 5
        // centésimas de semitono (2900 ppm); aquí se exige menos de 2.
        std::printf("  correccion entre %.0f y %.0f ppm\n", (r.stats.ratio_min - 1) * 1e6, (r.stats.ratio_max - 1) * 1e6);
        check(r.stats.ratio_min > 1 - 0.00115 && r.stats.ratio_max < 1 + 0.00115, "el tono varia menos de dos centesimas de semitono");
        // Lo consumido y lo entregado difieren justo en lo que difieren los relojes.
        const double drift = ((static_cast<double>(r.stats.in - r.minute.in) - r.stats.queued + r.minute.queued) / static_cast<double>(r.stats.out - r.minute.out) - 1) * 1e6;
        std::printf("  consumo medio %+.0f ppm\n", drift);
        check(std::abs(drift + ppm) < 20, "a la larga solo se corrige la diferencia entre relojes");
        check(noise < -75, "el remuestreo no ensucia el sonido");
    }
    {
        const Run r = play(20, 0, 9000, 0.05, on_time);
        double hz = 9000;
        check(noise_db(r.out, hz) < -70, "agudos limpios a 9 kHz");
    }
    {  // campos irregulares: hasta 25 ms tarde
        const Run r = play(60, 50, 1000, 0.5, [](std::uint64_t n) { return static_cast<double>(n * 7919 % 26) / 1000; });
        check(!r.stats.underruns, "aguanta campos con hasta 25 ms de retraso");
    }
    {  // el juego se para 300 ms y sigue: un corte, sin chasquido y sin acumular retraso
        const Run r = play(30, 0, 300, 0.5, [](std::uint64_t n) { return n >= 500 ? 0.3 : 0.0; });
        std::printf("parada: vacios=%llu silencio=%.0f ms salto_maximo=%.4f\n", static_cast<unsigned long long>(r.stats.underruns), static_cast<double>(r.stats.silent) / 48, r.step);
        check(r.stats.underruns == 1, "una parada es un solo corte");
        check(r.step < 0.025, "el corte entra y sale sin chasquido");  // la propia onda da 0,019 entre muestras
    }
    {  // la tarjeta deja de pedir medio segundo: al volver se tira lo atrasado
        EchoStream echo(kRate * 60 / 1000, correction);
        std::vector<std::int16_t> silence(kFieldFrames * 2);
        std::vector<float> block(480 * 2);
        for (int k = 0; k < 1000; ++k) {
            if (k % 2 == 0) echo.push(silence.data(), kFieldFrames);
            if (k < 200 || k >= 250) echo.pull(block.data(), 480);
        }
        const auto s = echo.stats();
        check(s.skips == 1 && s.queued < 1.4 * 2880, "el retraso acumulado no se queda");
    }
    return failures ? 1 : 0;
}
