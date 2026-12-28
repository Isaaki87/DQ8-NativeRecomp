// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Recorre los menús del título como lo haría un jugador: lee en qué pantalla está el juego y pulsa el mando.
// No escribe en la memoria. Comprueba el efecto de cada paso; ante algo inesperado suelta el mando y lo dice.
#pragma once
#include "launch/config.hpp"
#include "launch/dq8_pal.hpp"

#include <cstdint>
#include <string>

namespace alchemy::launch {

enum Button : std::uint16_t { kStart = 1 << 3, kUp = 1 << 4, kRight = 1 << 5, kDown = 1 << 6, kLeft = 1 << 7, kCross = 1 << 14 };

struct Goal {
    Start start = Start::original;
    std::optional<Aspect> aspect;
    std::string name;  // ya codificado para el juego
    int log = 0;       // 0 a 29. En partida nueva, el anfitrión garantiza antes que está libre
    int language = 0;  // el de la consola: cambia el teclado del nombre
};

class MenuPilot {
public:
    enum class Status { running, done, failed };
    explicit MenuPilot(Goal goal) : goal_(std::move(goal)), status_(goal_.start == Start::original ? Status::done : Status::running) {}
    // Una vez por VBlank. Devuelve los botones pulsados en ese campo.
    std::uint16_t tick(const dq8_pal::TitleView &view, std::uint64_t vblank);
    Status status() const { return status_; }
    const std::string &message() const { return message_; }

private:
    std::uint16_t decide(const dq8_pal::TitleView &view);
    std::uint16_t press(std::uint16_t button, std::uint32_t wait);
    std::uint16_t move(int from, int to, std::uint16_t less, std::uint16_t more);
    std::uint16_t fail(std::string why);
    std::uint16_t type_name(const dq8_pal::TitleView &view);

    Goal goal_;
    Status status_;
    std::string message_;
    std::uint64_t now_ = 0, release_at_ = 0, ready_at_ = 0, progress_at_ = 0;
    std::uint16_t held_ = 0;
    std::uint64_t signature_ = 0;
    bool seen_title_ = false, aspect_chosen_ = false, name_checked_ = false, log_confirmed_ = false;
};

}
