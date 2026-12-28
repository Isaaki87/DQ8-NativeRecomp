// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Música de los menús, por EchoAudio. Lee y descodifica en su propio hilo; al terminar se apaga y suelta la tarjeta de sonido.
#pragma once
#include <atomic>
#include <filesystem>
#include <string>
#include <thread>

namespace alchemy::launcher {

class Music {
public:
    ~Music() { cut(); }
    void play(const std::filesystem::path &iso, const std::string &track, double fade_in);  // si ya suena, sigue
    void volume(float v) { volume_ = v; }
    void fade_out(double seconds) { fade_out_ = seconds, stopping_ = true; }
    void cut();                                    // espera a que haya soltado la tarjeta
    bool playing() const { return running_.load(); }
private:
    void run(std::filesystem::path iso, std::string track, double fade_in);
    std::thread thread_;
    std::atomic<bool> running_{false}, stopping_{false};
    std::atomic<double> fade_out_{0};
    std::atomic<float> volume_{1};
};

}
