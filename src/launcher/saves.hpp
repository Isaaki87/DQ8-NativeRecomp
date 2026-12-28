// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Las partidas del perfil en una sola lista: las que guarda el juego en las iglesias y las de Adventure Save. Aquí solo se leen.
#pragma once
#include "save/adventure_save.hpp"
#include "session/control.hpp"

#include <map>

namespace alchemy::launcher {

struct SaveEntry {
    enum class Refusal { none, version, later, damaged } refusal = Refusal::none;  // later: hay una partida de iglesia posterior
    bool church = false;
    int log = 0;                 // iglesia, de 1 a 30
    std::string slot;            // Adventure Save
    std::int64_t when = 0;       // segundos desde 1970
    std::string hero;            // vacío si no se sabe
    int level = 0;
    std::int64_t seconds = -1;   // tiempo de juego
    bool modified = false, wide = false;
    std::filesystem::path picture;
};

class Saves {
public:
    explicit Saves(std::filesystem::path profile_dir) : dir_(std::move(profile_dir)) {}
    // De la más reciente a la más antigua. `here` es la identidad de esta compilación.
    std::vector<SaveEntry> read(const save::Identity &here);
    // Lo que se enseña de un estado y no va dentro de él. Si falta, la partida se carga igual.
    void describe(const std::string &slot, std::int64_t when, const session::Game &game) const;
    std::string free_slot() const;  // vacío si los 99 están ocupados
private:
    std::filesystem::path dir_;
    struct Header { std::filesystem::file_time_type time; std::uintmax_t bytes; std::optional<save::Info> info; };
    std::map<std::string, Header> headers_;  // no se releen megas por cada visita
};

}
