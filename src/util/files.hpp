// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Lectura con tope y escritura atómica y persistente: se escribe al lado, se fuerza a disco y se renombra. Un corte, también de
// corriente, deja entero el fichero anterior o el nuevo.
#pragma once
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace alchemy::util {

using Bytes = std::vector<std::uint8_t>;

// Las rutas viajan en UTF-8; path::string() usa la página de códigos de Windows y lanza con otros alfabetos.
inline std::filesystem::path from_utf8(const std::string &s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }
inline std::string to_utf8(const std::filesystem::path &p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); }

inline Bytes read_file(const std::filesystem::path &path, std::uint64_t most) {
    std::error_code ec;
    const std::uint64_t size = std::filesystem::file_size(path, ec);
    if (ec) throw std::runtime_error("no se puede leer " + to_utf8(path));
    if (size > most) throw std::runtime_error(to_utf8(path) + " es demasiado grande para lo que deberia ser");
    Bytes data(static_cast<std::size_t>(size));
    std::ifstream in(path, std::ios::binary);
    if (!in.read(reinterpret_cast<char *>(data.data()), static_cast<std::streamsize>(size)) && size) throw std::runtime_error("no se puede leer " + to_utf8(path));
    return data;
}

enum class Overwrite { no, yes };

// Al volver, el contenido y el cambio de nombre están en el disco y no solo en la caché del sistema. Si algo falla, lanza y
// el fichero anterior sigue entero.
void write_atomic(const std::filesystem::path &path, std::span<const std::uint8_t> data, Overwrite overwrite);

}
