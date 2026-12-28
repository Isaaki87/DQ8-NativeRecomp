// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// --inyectar acopla la simulación a la presentación, el error que esta arquitectura evita: la prueba debe fallar.
#include "clock/relojes.hpp"

#include <cstdio>
#include <cstring>
#include <thread>

using namespace alchemy::clock;

namespace {
int g_failures = 0;
void check(bool ok, const char *what) {
    std::printf("%s %s\n", ok ? "ok  " : "FALLA", what);
    g_failures += !ok;
}
constexpr Nanos kSecond = 1'000'000'000ull;

struct Outcome { std::uint64_t fields, shown, repeated, lost; };

// 100 s con dos hilos simulados. La presentación se para 700 ms cada 10 s.
Outcome run(Rate display, bool coupled) {
    SimulationClock sim(kPalFields);
    Mailbox<std::uint64_t> box;
    const TickClock screen(display);
    sim.start(0);
    Outcome o{};
    std::uint64_t vsync = 1;
    const Nanos end = 100 * kSecond;
    for (;;) {
        const Nanos at_field = sim.next(), at_vsync = screen.due(vsync), now = std::min(at_field, at_vsync);
        if (now > end) break;
        const bool stalled = now % (10 * kSecond) < 700'000'000ull;
        if (coupled ? now == at_vsync && !stalled : now == at_field) {
            const std::uint64_t due = coupled ? 1 : sim.take(now);
            if (coupled) sim.take(now);
            for (std::uint64_t i = 0; i < due; ++i) box.back() = ++o.fields, o.lost += box.publish();
        } else if (coupled && now == at_field) sim.take(now);
        if (now == at_vsync) {
            ++vsync;
            if (!stalled) ++(box.update() ? o.shown : o.repeated);
        }
    }
    return o;
}

}

int main(int argc, char **argv) {
    const bool inject = argc > 1 && !std::strcmp(argv[1], "--inyectar");

    const TickClock pal(kPalFields), ntsc(Rate{60000, 1001});
    check(pal.due(1) == 20'000'000ull && pal.ticks(19'999'999ull) == 0 && pal.ticks(20'000'000ull) == 1, "un campo PAL son 20 ms exactos");
    bool exact = true;
    for (std::uint64_t n : {1ull, 2ull, 59ull, 60ull, 59999ull, 60001ull, 123456789ull}) exact &= ntsc.ticks(ntsc.due(n)) == n && ntsc.ticks(ntsc.due(n) - 1) == n - 1;
    check(exact, "59,94 Hz sin error acumulado");

    for (const Rate display : {Rate{30, 1}, Rate{50, 1}, Rate{60, 1}, Rate{60000, 1001}, Rate{144, 1}}) {
        const Outcome o = run(display, inject);
        std::printf("     pantalla %.2f Hz: %llu campos, %llu imagenes nuevas, %llu repetidas, %llu sin mostrar\n", static_cast<double>(display.num) / static_cast<double>(display.den),
                    static_cast<unsigned long long>(o.fields), static_cast<unsigned long long>(o.shown), static_cast<unsigned long long>(o.repeated), static_cast<unsigned long long>(o.lost));
        check(o.fields == 5000, "5000 campos en 100 s aunque la presentacion cambie de ritmo o se pare");
    }

    SimulationClock sim(kPalFields, 5);
    sim.start(0);
    check(sim.take(kSecond) == 5 && sim.discarded() == 45, "tras 1 s parado, 5 campos y 45 descartados");
    check(sim.take(kSecond) == 0 && sim.take(kSecond + 20'000'000ull) == 1, "despues sigue al ritmo normal");
    sim.pause(2 * kSecond);
    check(sim.take(5 * kSecond) == 0, "en pausa no avanza");
    const std::uint64_t before = sim.fields() + sim.discarded();
    sim.resume(12 * kSecond);
    check(sim.take(12 * kSecond) <= 5 && sim.fields() + sim.discarded() == 100 && before == 51, "la pausa no deja deuda");

    for (const double drift : {-300e-6, 300e-6}) {  // tarjeta 300 ppm lenta o rapida, una hora
        const AudioPace pace(2400);
        double queued = 2400, low = queued, high = queued;
        for (int block = 0; block < 3600 * 100; ++block) {
            queued += 480.0;
            queued -= 480.0 * (1.0 + drift) * pace.ratio(static_cast<std::uint32_t>(queued));
            low = std::min(low, queued), high = std::max(high, queued);
        }
        std::printf("     deriva %+.0f ppm: cola entre %.0f y %.0f\n", drift * 1e6, low, high);
        check(low > 1200 && high < 3600, "la cola de audio queda acotada durante una hora");
    }

    static_assert(simulation_rate(50).has_value());
    static_assert(!simulation_rate(60).has_value(), "60 FPS bloqueados hasta certificar el audio");

    struct Picture { std::uint64_t words[512]; };
    static Mailbox<Picture> box;
    std::atomic<bool> done{false};
    std::uint64_t torn = 0, backwards = 0, seen = 0;
    std::thread consumer([&] {
        std::uint64_t last = 0;
        for (bool final = false; !final;) {
            final = done.load(std::memory_order_acquire);
            if (!box.update()) continue;
            const Picture &p = box.front();
            for (const std::uint64_t w : p.words) torn += w != p.words[0];
            backwards += p.words[0] <= last;
            last = p.words[0], ++seen;
        }
        backwards += last != 200000;
    });
    for (std::uint64_t n = 1; n <= 200000; ++n) {
        for (std::uint64_t &w : box.back().words) w = n;
        box.publish();
    }
    done.store(true, std::memory_order_release);
    consumer.join();
    std::printf("     buzon con dos hilos: %llu imagenes vistas de 200000\n", static_cast<unsigned long long>(seen));
    check(!torn && !backwards && seen, "ninguna imagen partida ni atrasada, y llega la ultima");
    return g_failures ? 1 : 0;
}
