// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Qué partidas guardadas ha tocado WHACK. Vive en el perfil, aparte: ni la tarjeta ni los .alcsave cambian y todo se sigue cargando.
// Un diario se reconoce por la huella de su contenido, así que uno restaurado de una copia conserva su marca y uno regrabado limpio, no.
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace alchemy::whack {

using Logs = std::map<int, std::string>;  // diario 1 a 30 -> huella
Logs read_logs(std::span<const std::uint8_t> card);

class Ledger {
public:
    explicit Ledger(const std::filesystem::path &profile_dir);  // si no hay marcas, no crea nada
    bool empty() const { return marks_.empty(); }
    bool log_marked(const std::string &print) const { return marks_.contains("diario " + print); }
    bool state_marked(const std::string &id) const { return marks_.contains("estado " + id); }
    std::vector<int> marked(const Logs &logs) const;
    // Antes de escribir la tarjeta: los diarios que cambian quedan marcados o limpios según `modified`.
    void saving(const Logs &before, const Logs &after, bool modified);
    void state(const std::string &id);

private:
    void write() const;
    std::filesystem::path file_;
    std::set<std::string> marks_;
};

}
