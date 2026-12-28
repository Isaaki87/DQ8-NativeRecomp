// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Relojes independientes de simulación, audio y presentación (docs/RELOJES.md).
//
// La simulación avanza por campos PAL según el tiempo del anfitrión y nunca espera a la presentación ni al audio.
// La presentación toma la última imagen terminada. El audio absorbe la deriva de la tarjeta ajustando su remuestreo.
// Nada de este fichero consulta el reloj del sistema: el tiempo entra como argumento y las pruebas son deterministas.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <optional>

namespace alchemy::clock {

using Nanos = std::uint64_t;

struct Rate {
    std::uint64_t num, den;  // num / den por segundo
};

// Campos PAL por segundo, los mismos que cuenta el runtime (kEeClock / 50).
inline constexpr Rate kPalFields{50, 1};

// Los 60 FPS de simulación están bloqueados hasta certificar el audio original (HANDOFF.md, D3). Cambiar este valor
// exige esa certificación: no hay opción, variable de entorno ni ajuste que lo sustituya.
inline constexpr bool kSimulation60Certified = false;

constexpr std::optional<Rate> simulation_rate(unsigned fields_per_second) {
    if (fields_per_second == 50) return kPalFields;
    if (fields_per_second == 60 && kSimulation60Certified) return Rate{60, 1};
    return std::nullopt;
}

// Ticks enteros de un ritmo exacto, sin acumular error de redondeo.
class TickClock {
public:
    explicit constexpr TickClock(Rate rate) : rate_(rate) {}

    // Ticks vencidos entre `start` y `now`.
    constexpr std::uint64_t ticks(Nanos elapsed) const {
        const std::uint64_t scale = rate_.den * 1'000'000'000ull;
        return elapsed / scale * rate_.num + elapsed % scale * rate_.num / scale;
    }
    // Primer instante en que ticks() vale n.
    constexpr Nanos due(std::uint64_t n) const {
        const std::uint64_t scale = rate_.den * 1'000'000'000ull;
        return n / rate_.num * scale + (n % rate_.num * scale + rate_.num - 1) / rate_.num;
    }

private:
    Rate rate_;
};

// Reloj de la simulación. Solo lo consulta el hilo que simula.
class SimulationClock {
public:
    // max_debt: campos que se recuperan de golpe tras un parón del propio hilo. El exceso se descarta y se cuenta:
    // el juego se retrasa respecto a la pared, pero no corre de más.
    explicit SimulationClock(Rate rate, std::uint64_t max_debt = 5) : clock_(rate), max_debt_(max_debt) {}

    void start(Nanos now) { origin_ = now, run_ = 0, discarded_ = 0, paused_ = false; }
    void pause(Nanos now) { if (!paused_) paused_ = true, paused_at_ = now; }
    void resume(Nanos now) { if (paused_) paused_ = false, origin_ += now - paused_at_; }

    // Campos que hay que simular ahora. Quien llama los simula todos.
    std::uint64_t take(Nanos now) {
        if (paused_ || now < origin_) return 0;
        const std::uint64_t target = clock_.ticks(now - origin_);
        std::uint64_t due = target - run_ - discarded_;
        if (due > max_debt_) discarded_ += due - max_debt_, due = max_debt_;
        run_ += due;
        return due;
    }
    // Instante en que vence el siguiente campo.
    Nanos next() const { return origin_ + clock_.due(run_ + discarded_ + 1); }
    std::uint64_t fields() const { return run_; }
    std::uint64_t discarded() const { return discarded_; }

private:
    TickClock clock_;
    std::uint64_t max_debt_, run_ = 0, discarded_ = 0;
    Nanos origin_ = 0, paused_at_ = 0;
    bool paused_ = true;
};

// Buzón de una imagen entre un hilo que produce y otro que presenta. Ninguno espera al otro: publicar siempre
// termina, y quien presenta recibe la última imagen completa o sabe que repite la anterior.
template <typename T>
class Mailbox {
public:
    T &back() { return slots_[back_]; }
    // Devuelve true si la imagen anterior no llegó a presentarse.
    bool publish() {
        const std::uint32_t old = middle_.exchange(back_ | kFresh, std::memory_order_acq_rel);
        back_ = old & kIndex;
        return (old & kFresh) != 0;
    }
    // Pasa a la última imagen publicada. false: no hay otra nueva y front() sigue siendo la misma.
    bool update() {
        if (!(middle_.load(std::memory_order_acquire) & kFresh)) return false;
        front_ = middle_.exchange(front_, std::memory_order_acq_rel) & kIndex;
        return true;
    }
    const T &front() const { return slots_[front_]; }

private:
    static constexpr std::uint32_t kIndex = 3, kFresh = 4;
    std::array<T, 3> slots_{};
    std::uint32_t back_ = 0, front_ = 1;
    std::atomic<std::uint32_t> middle_{2};
};

// Relación de remuestreo del audio según lo llena que esté la cola del dispositivo. El SPU2 produce al ritmo de la
// simulación y la tarjeta consume al suyo: esta corrección, acotada, evita que la cola se vacíe o crezca sin fin.
class AudioPace {
public:
    explicit constexpr AudioPace(std::uint32_t target_frames, double limit = 0.005) : target_(target_frames), limit_(limit) {}
    // Muestras de entrada consumidas por cada muestra de salida: >1 vacía la cola.
    constexpr double ratio(std::uint32_t queued_frames) const {
        const double error = (static_cast<double>(queued_frames) - target_) / target_;
        return 1.0 + std::clamp(error * limit_, -limit_, limit_);
    }

private:
    double target_, limit_;
};

}
