// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// EchoAudio: lleva el sonido de la SPU2 a la tarjeta sin que ninguno de los dos marque el paso al otro (docs/ECHOAUDIO.md).
//
// El hilo que simula deja 960 muestras por campo; la tarjeta pide las suyas cuando quiere. Entre ambos hay una cola y un remuestreo
// que corrige la diferencia entre los dos relojes. Nada de este fichero toca el sistema: se prueba con relojes inventados.
#pragma once
#include "clock/relojes.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace alchemy::audio {

inline constexpr std::uint32_t kRate = 48000, kFieldFrames = kRate / 50;

struct EchoStats {
    std::uint64_t in = 0, out = 0;   // muestras recibidas de la SPU2 y entregadas a la tarjeta
    std::uint64_t underruns = 0;     // veces que la cola se quedó sin sonido
    std::uint64_t silent = 0;        // muestras de silencio entregadas por eso, sin contar la espera inicial
    std::uint64_t skips = 0, skipped = 0;  // recortes de la cola por exceso y muestras perdidas en ellos
    double queued = 0;               // nivel medio de la cola, en muestras
    double ratio = 1, ratio_min = 1, ratio_max = 1;  // remuestreo aplicado
};

class EchoStream {
public:
    explicit EchoStream(std::uint32_t target_frames = kRate * 60 / 1000, double max_correction = 0.005);

    // Hilo que simula. Nunca espera: si no cabe, se pierde y se cuenta.
    void push(const std::int16_t *stereo, std::size_t frames);
    // Hilo de la tarjeta. Siempre entrega `frames`, con silencio si hace falta.
    void pull(float *stereo, std::size_t frames);

    EchoStats stats() const;
    std::uint32_t target() const { return target_; }

private:
    static constexpr std::uint32_t kCapacity = 1u << 16, kMask = kCapacity - 1;  // 1,37 s
    static constexpr int kTaps = 32, kPhases = 512, kFade = 240;                 // 5 ms
    enum class State { priming, playing, draining };

    void render(float *stereo, std::size_t frames);

    std::unique_ptr<std::int16_t[]> ring_;
    std::unique_ptr<std::array<float, kTaps>[]> kernel_;
    std::atomic<std::uint64_t> head_{0}, tail_{0};
    std::uint32_t target_, ceiling_;
    clock::AudioPace pace_;
    // Solo del hilo de la tarjeta.
    State state_ = State::priming;
    double phase_ = 0, level_ = 0;
    int gain_ = 0;  // de 0 a kFade
    bool skipping_ = false, started_ = false;
    std::atomic<std::uint64_t> in_{0}, out_{0}, underruns_{0}, silent_{0}, skips_{0}, skipped_{0};
    std::atomic<double> queued_{0}, ratio_{1}, ratio_min_{1}, ratio_max_{1};
};

}
