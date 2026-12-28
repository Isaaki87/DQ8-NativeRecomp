// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// «clave = valor» por línea, con # para comentarios. Lo usan la configuración y los temas.
#pragma once
#include "util/files.hpp"

#include <map>
#include <string>

namespace alchemy::launcher {

using Values = std::map<std::string, std::string, std::less<>>;

inline Values read_values(const std::filesystem::path &file) {
    Values out;
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) return out;
    const auto data = util::read_file(file, 1u << 20);
    std::string all(data.begin(), data.end());
    if (all.starts_with("\xEF\xBB\xBF")) all.erase(0, 3);  // el Bloc de notas
    const auto trim = [](std::string s) {
        const auto a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
        return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
    };
    for (std::size_t a = 0; a < all.size();) {
        const std::size_t b = std::min(all.find('\n', a), all.size());
        const std::string line = trim(all.substr(a, b - a));
        a = b + 1;
        const auto eq = line.find('=');
        if (!line.empty() && line[0] != '#' && eq != std::string::npos) out[trim(line.substr(0, eq))] = trim(line.substr(eq + 1));
    }
    return out;
}

inline void write_values(const std::filesystem::path &file, const Values &values, const std::string &comment) {
    std::string s = "# " + comment + "\n";
    for (const auto &[k, v] : values) s += k + " = " + v + "\n";
    std::filesystem::create_directories(file.parent_path());
    util::write_atomic(file, {reinterpret_cast<const std::uint8_t *>(s.data()), s.size()}, util::Overwrite::yes);
}

}
