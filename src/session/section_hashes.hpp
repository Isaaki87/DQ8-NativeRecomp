// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Huella de cada parte de la máquina: dice cuál difiere entre dos ejecuciones, no solo que difieren.
#pragma once
#include "ps2/system.hpp"
#include "save/adventure_save.hpp"

#include <span>
#include <string>

namespace alchemy::session {

// "VBLANK ciclo=N seccion=huella ...", sin salto de línea. Solo en un punto de control.
inline std::string section_hashes() {
    util::Bytes state;
    std::vector<std::pair<std::string, std::size_t>> parts;
    std::string line = std::to_string(ps2::frame_count());
    if (!ps2::save_state(state, parts)) return line + " sin-captura";
    line += " ciclo=" + std::to_string(ps2::now());
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const std::size_t end = i + 1 < parts.size() ? parts[i + 1].second : state.size();
        line += " " + parts[i].first + "=" + util::hex(save::hash128(std::span(state).subspan(parts[i].second, end - parts[i].second))).substr(0, 16);
    }
    return line;
}

}
