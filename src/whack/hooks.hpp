// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Lo que WHACK hace dentro de dos funciones del juego. Solo lo usa el hilo que simula; apagado, cuesta una comparación.
#pragma once
#include <cstdint>

namespace alchemy::whack {

struct Hooks {
    bool armed = false;  // alguno de los de abajo
    bool infinite_hp = false, one_hit = false;
    std::uint32_t experience = 1, gold = 1;
};
extern Hooks g_hooks;

// Justo antes de que el juego sume `delta` a los HP de un combatiente. Solo cambia sus HP previos: el daño que se ve es el original.
void before_add_hp(std::uint8_t *ram, std::uint32_t unit, std::int32_t delta);
// Justo antes de que el juego sume lo que dan los enemigos vencidos: una vez por victoria.
void before_reward(std::uint8_t *ram, std::uint32_t roster);

}
