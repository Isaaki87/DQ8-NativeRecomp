// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Las cinemáticas .MVI del disco del usuario. Solo lee la ISO: nada se copia ni se versiona, tampoco la clave, que se deduce del disco.
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace alchemy::zing {

struct Movie {
    std::string name;  // dentro de /MOVIE, sin extensión y con barras: «E904/904_A1_W»
    std::uint32_t sector = 0;
    std::uint64_t bytes = 0;
};

class Movies {
public:
    explicit Movies(const std::filesystem::path &iso);  // lanza si no se lee o no están
    const std::vector<Movie> &list() const { return list_; }
    const Movie *find(const std::string &name) const;
    // El vídeo MPEG-2 elemental, sin tapar.
    std::vector<std::uint8_t> video(const Movie &movie) const;

private:
    std::vector<std::uint8_t> read(std::uint64_t at, std::uint64_t bytes) const;
    void walk(std::uint32_t sector, std::uint32_t bytes, const std::string &inside, int depth);
    std::filesystem::path iso_;
    std::vector<Movie> list_;
    std::array<std::uint8_t, 2048> key_{};
};

}
