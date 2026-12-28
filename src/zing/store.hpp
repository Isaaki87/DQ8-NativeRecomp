// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Cinemáticas restauradas en el disco del usuario, por bloques: así se generan a trozos, se reanudan, se comprueban y se trasladan.
// Contienen vídeo del juego: son para uso personal, y nunca van a Git ni a una publicación.
#pragma once
#include "util/files.hpp"
#include "zing/mvi.hpp"

#include <functional>
#include <optional>

namespace alchemy::zing {

inline constexpr const char *kEdition = "SLES-53974", *kVersion = "1";
inline constexpr int kHeights[] = {720, 1080, 2160};
inline constexpr std::uint32_t kBlock = 50;  // imágenes originales por bloque: dos segundos

struct Block {
    std::uint32_t first = 0, count = 0;
    std::uint64_t bytes = 0;
    std::string sha;
};

struct Index {  // una cinemática a una resolución
    std::string movie, source, model, version = kVersion;  // `source`: SHA-256 del .MVI tal como está en el disco
    std::uint32_t pictures = 0;  // a la cadencia de este índice
    int width = 0, height = 0, fps = 25;  // 25, la original, o 60
    std::vector<Block> blocks;  // en orden, sin solaparse; pueden faltar
    std::uint32_t done() const;
    std::uint64_t bytes() const;
    bool complete() const { return pictures && done() == pictures; }
    const Block *at(std::uint32_t picture) const;
    std::string text() const;
};
std::vector<Index> parse_indexes(const std::string &text);  // lanza si algo no cuadra

std::string source_hash(const std::filesystem::path &iso, const Movie &movie);
// Cuántas imágenes a 60 por segundo ocupan lo mismo que `pictures` a 25: la k se ve en el instante k/60.
inline std::uint32_t pictures_at(std::uint32_t pictures, int fps) { return fps == 60 ? (pictures * 12 + 4) / 5 : pictures; }
int width_for(const std::string &movie, int height);  // 16:9 en las que acaban en «_W», 4:3 en las demás

using Progress = std::function<bool(const std::string &movie, std::uint64_t done, std::uint64_t total)>;  // no: cancelar

struct PackReport { std::uint32_t added = 0, present = 0, skipped = 0; std::uint64_t bytes = 0; bool cancelled = false; std::vector<std::string> notes; };

class Store {
public:
    explicit Store(std::filesystem::path root) : root_(std::move(root)) {}
    const std::filesystem::path &root() const { return root_; }
    std::optional<Index> load(const std::string &movie, int height, int fps) const;  // nada si falta o está dañado
    std::vector<Index> all() const;
    std::filesystem::path file(const Index &index, const Block &block) const;
    void add(Index &index, std::uint32_t first, std::uint32_t count, std::span<const std::uint8_t> data);  // atómico: primero el bloque y luego el índice
    util::Bytes read(const Index &index, const Block &block) const;  // lanza si falta o su huella no coincide
    std::vector<std::uint32_t> verify(Index &index, bool drop);  // bloques malos; con `drop`, dejan de contar y se volverán a generar
    std::uint64_t bytes() const;
    void clean_partial() const;  // restos de una escritura cortada

    // Portable Pack: un solo archivo con todo o parte. Solo sirve para el mismo disco y no depende de la GPU que lo hizo.
    PackReport export_pack(const std::filesystem::path &to, const std::vector<Index> &what, const Progress &progress) const;
    // `most`: bytes que puede ocupar la carpeta como mucho.
    PackReport import_pack(const std::filesystem::path &from, const std::filesystem::path &iso, const Movies &movies, std::uint64_t most, const Progress &progress);

private:
    std::filesystem::path folder(const std::string &movie, int height, int fps) const;
    void save(const Index &index) const;
    std::filesystem::path root_;
};

}
