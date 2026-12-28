// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "audio/echo.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace alchemy::audio {
namespace {

constexpr auto kRelaxed = std::memory_order_relaxed;

double bessel_i0(double x) {
    double sum = 1, term = 1;
    for (int k = 1; k < 40; ++k) term *= x / (2 * k) * (x / (2 * k)), sum += term;
    return sum;
}

}

// Seno cardinal con ventana de Kaiser. En la fase 0 deja pasar las muestras tal cual: sin corrección de reloj no se altera nada.
EchoStream::EchoStream(std::uint32_t target_frames, double max_correction)
    : ring_(new std::int16_t[std::size_t{kCapacity} * 2]{}), kernel_(new std::array<float, kTaps>[kPhases + 1]), target_(std::clamp(target_frames, 2 * kFieldFrames, kCapacity / 4)),
      ceiling_(target_ + kRate / 5), pace_(target_, max_correction) {
    constexpr double kBeta = 8.0;
    for (int p = 0; p <= kPhases; ++p) {
        double sum = 0;
        std::array<double, kTaps> k{};
        for (int i = 0; i < kTaps; ++i) {
            const double x = i - (kTaps / 2 - 1) - static_cast<double>(p) / kPhases, w = x / (kTaps / 2);
            const double sinc = x == 0 ? 1 : std::sin(std::numbers::pi * x) / (std::numbers::pi * x);
            sum += k[i] = std::abs(w) >= 1 ? 0 : sinc * bessel_i0(kBeta * std::sqrt(1 - w * w)) / bessel_i0(kBeta);
        }
        for (int i = 0; i < kTaps; ++i) kernel_[p][i] = static_cast<float>(k[i] / sum);
    }
}

void EchoStream::push(const std::int16_t *stereo, std::size_t frames) {
    const auto head = head_.load(kRelaxed);
    const std::size_t room = kCapacity - static_cast<std::size_t>(head - tail_.load(std::memory_order_acquire));
    const std::size_t fit = std::min(frames, room);
    for (std::size_t done = 0; done < fit;) {
        const std::size_t at = (head + done) & kMask, n = std::min<std::size_t>(fit - done, kCapacity - at);
        std::memcpy(&ring_[at * 2], stereo + done * 2, n * 4);
        done += n;
    }
    head_.store(head + fit, std::memory_order_release);
    in_.fetch_add(frames, kRelaxed);
    if (fit < frames) skips_.fetch_add(1, kRelaxed), skipped_.fetch_add(frames - fit, kRelaxed);
}

void EchoStream::pull(float *stereo, std::size_t frames) {
    // Por tramos cortos, para que la corrección y los fundidos no dependan de cuánto pida la tarjeta de una vez.
    for (std::size_t done = 0; done < frames;) {
        const std::size_t n = std::min<std::size_t>(frames - done, kFade);
        render(stereo + done * 2, n);
        done += n;
    }
    out_.fetch_add(frames, kRelaxed);
}

void EchoStream::render(float *out, std::size_t frames) {
    std::uint64_t tail = tail_.load(kRelaxed);
    auto queued = static_cast<double>(head_.load(std::memory_order_acquire) - tail);
    if (state_ == State::priming) {
        if (queued < target_ + kTaps) {
            std::fill_n(out, frames * 2, 0.0f);
            if (started_) silent_.fetch_add(frames, kRelaxed);
            return;
        }
        // Se empieza justo en el objetivo: el sobrante, menos de un campo, obligaría a correr al principio para gastarlo.
        const auto extra = static_cast<std::uint64_t>(queued) - target_;
        tail += extra, queued -= static_cast<double>(extra);
        if (started_) skipped_.fetch_add(extra, kRelaxed);
        state_ = State::playing, started_ = true, level_ = queued;
    }
    // La cola sube a golpes de un campo; el nivel que gobierna el reloj es su media de unos dos segundos.
    level_ += (queued - level_) * static_cast<double>(frames) / (2.0 * kRate);
    const double ratio = pace_.ratio(static_cast<std::uint32_t>(std::max(level_, 0.0)));
    queued_.store(level_, kRelaxed), ratio_.store(ratio, kRelaxed);
    if (ratio < ratio_min_.load(kRelaxed)) ratio_min_.store(ratio, kRelaxed);
    if (ratio > ratio_max_.load(kRelaxed)) ratio_max_.store(ratio, kRelaxed);
    if (queued > ceiling_ && !skipping_) skipping_ = true;

    for (std::size_t n = 0; n < frames; ++n) {
        if (queued < kTaps) {  // vacía del todo: el fundido ya debería haber terminado
            std::fill(out + n * 2, out + frames * 2, 0.0f);
            silent_.fetch_add(frames - n, kRelaxed);
            if (state_ != State::draining) underruns_.fetch_add(1, kRelaxed);
            state_ = State::priming, gain_ = 0;
            break;
        }
        // Se apaga cuando solo queda el sonido justo para el fundido; si llega más a tiempo, vuelve a subir.
        if (state_ == State::playing && queued < kTaps + kFade) state_ = State::draining, underruns_.fetch_add(1, kRelaxed);
        else if (state_ == State::draining && queued >= kTaps + 2 * kFade) state_ = State::playing;
        const bool down = state_ == State::draining || skipping_;
        gain_ = std::clamp(gain_ + (down ? -1 : 1), 0, kFade);
        if (skipping_ && gain_ == 0) {
            const auto cut = static_cast<std::uint64_t>(queued) - target_;
            tail += cut, queued -= static_cast<double>(cut), level_ = queued;
            skips_.fetch_add(1, kRelaxed), skipped_.fetch_add(cut, kRelaxed);
            skipping_ = false;
        }
        const double at = phase_ * kPhases;
        const int p = static_cast<int>(at);
        const auto f = static_cast<float>(at - p);
        float l = 0, r = 0;
        for (int i = 0; i < kTaps; ++i) {
            const float k = kernel_[p][i] + (kernel_[p + 1][i] - kernel_[p][i]) * f;
            const std::size_t s = ((tail + i) & kMask) * 2;
            l += k * ring_[s], r += k * ring_[s + 1];
        }
        const float g = static_cast<float>(gain_) / (kFade * 32768.0f);
        out[n * 2] = l * g, out[n * 2 + 1] = r * g;
        phase_ += ratio;
        const int step = static_cast<int>(phase_);
        phase_ -= step, tail += step, queued -= step;
    }
    tail_.store(tail, std::memory_order_release);
}

EchoStats EchoStream::stats() const {
    return {in_.load(kRelaxed), out_.load(kRelaxed), underruns_.load(kRelaxed), silent_.load(kRelaxed), skips_.load(kRelaxed), skipped_.load(kRelaxed),
            queued_.load(kRelaxed), ratio_.load(kRelaxed), ratio_min_.load(kRelaxed), ratio_max_.load(kRelaxed)};
}

}
