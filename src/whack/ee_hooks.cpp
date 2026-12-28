// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Se compila con el código traducido, una vez por juego de instrucciones. CMake renombra a *_original las dos unidades que contienen las
// funciones de whack/pal.hpp; aquí se define el nombre que llama todo lo demás. Ni el código generado ni el motor cambian.
#include "whack/hooks.hpp"
#include "whack/pal.hpp"

#include "units.hpp"

namespace gen {

void unit_0096_original(ps2::Cpu &c, std::uint32_t entry, std::uint32_t depth);
void unit_0097_original(ps2::Cpu &c, std::uint32_t entry, std::uint32_t depth);
extern const std::uint16_t entries_0096[4096];
extern const std::uint16_t entries_0097[4096];

namespace pal = alchemy::whack::pal;

void unit_0096(ps2::Cpu &c, std::uint32_t entry, std::uint32_t depth) {
    if (alchemy::whack::g_hooks.armed && entry == entries_0096[(pal::kReward - pal::kRewardUnit) / 4]) [[unlikely]]
        alchemy::whack::before_reward(ps2::g_ram, c.r[4].w[0]);
    unit_0096_original(c, entry, depth);
}

void unit_0097(ps2::Cpu &c, std::uint32_t entry, std::uint32_t depth) {
    if (alchemy::whack::g_hooks.armed && entry == entries_0097[(pal::kAddHp - pal::kAddHpUnit) / 4]) [[unlikely]]
        alchemy::whack::before_add_hp(ps2::g_ram, c.r[4].w[0], static_cast<std::int32_t>(c.r[5].w[0]));
    unit_0097_original(c, entry, depth);
}

}
