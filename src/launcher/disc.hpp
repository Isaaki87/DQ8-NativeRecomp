// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Lo que el lanzador lee del disco del usuario, sin extraer nada: si es la edición PAL, y la música de los menús.
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace alchemy::launcher {

enum class DiscCheck { ok, missing, unreadable, not_a_game, other_region, other_game, damaged };

// Mira la etiqueta del disco y la huella del ejecutable: décimas de segundo, no lee los 4 GB.
DiscCheck check_disc(const std::filesystem::path &iso);
// Un fichero del disco, por su ruta: "BIN/BATTLE.BIN".
std::vector<std::uint8_t> read_disc_file(const std::filesystem::path &iso, const std::string &name);
// La que haya en la carpeta. Si hay varias, la primera que valga; si ninguna vale, la primera.
std::filesystem::path find_disc(const std::filesystem::path &folder);

class Track {  // una pista de música del disco (ADPCM de Level-5), a trozos
public:
    // Las escalas del formato se leen del ejecutable del propio disco. Lanza si la pista no está.
    Track(const std::filesystem::path &iso, const std::string &name);
    std::size_t read(std::int16_t *stereo, std::size_t frames);  // da la vuelta sola; siempre `frames`
    std::uint32_t rate() const { return rate_; }
private:
    void block();
    std::vector<std::uint8_t> data_;
    std::array<std::int32_t, 32> scale_{};
    std::size_t filters_ = 0, first_ = 0, blocks_ = 0, at_ = 0, used_ = 32, loop_ = 0;
    std::uint32_t rate_ = 48000;
    int channels_ = 2;
    std::int64_t history_[2][3]{};
    std::int16_t out_[64]{};
};

}
