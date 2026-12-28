// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Tarjeta de memoria virtual de 8 MB: formato, listado, importación y exportación de partidas PAL.
// Trabaja sobre la imagen en memoria; nunca interpreta el contenido de una partida ni lo modifica.
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace alchemy::memcard {

inline constexpr std::size_t kPageData = 512, kPageRaw = 528, kPages = 0x4000;
inline constexpr std::size_t kRawBytes = kPageRaw * kPages;      // imagen con ECC, la que usa el runtime
inline constexpr std::size_t kPlainBytes = kPageData * kPages;   // imagen sin ECC, solo para importar
inline constexpr std::string_view kDq8Prefix = "BESLES-53974";   // único juego y región admitidos
inline constexpr int kDq8Logs = 30;                              // diarios que ofrece el juego (6 páginas de 5)

using Stamp = std::array<std::uint8_t, 8>;

struct File {
    std::string name;
    std::uint16_t mode = 0x8497;
    Stamp created{}, modified{};
    std::vector<std::uint8_t> data;
};
struct Save {
    std::string name;
    std::uint16_t mode = 0x8427;
    Stamp created{}, modified{};
    std::vector<File> files;
};
struct SaveInfo {
    std::string name;
    std::size_t files = 0;
    std::uint64_t bytes = 0;
};

class Card {
public:
    static Card formatted();
    // Admite la imagen con ECC (8 650 752 bytes) o sin él (8 388 608). Lanza si no es una tarjeta formateada legible.
    static Card parse(std::span<const std::uint8_t> image);
    static Card open(const std::filesystem::path &path);

    const std::vector<std::uint8_t> &image() const { return raw_; }
    std::vector<SaveInfo> saves() const;
    std::uint64_t free_bytes() const;
    bool contains(std::string_view save) const;
    Save extract(std::string_view save) const;
    // Lanza si ya existe una partida con ese nombre y `replace` es falso, o si no cabe. Si lanza, la tarjeta no cambia.
    void insert(const Save &save, bool replace = false);
    // Páginas cuyo ECC no corresponde a sus datos.
    std::size_t bad_ecc_pages() const;

private:
    struct Entry;
    std::vector<std::uint8_t> cluster(std::uint32_t absolute) const;
    void put_cluster(std::uint32_t absolute, std::span<const std::uint8_t> data);
    std::uint32_t fat(std::uint32_t n) const;
    void set_fat(std::uint32_t n, std::uint32_t value);
    std::vector<std::uint32_t> chain(std::uint32_t first) const;
    std::uint32_t allocate();
    std::vector<std::uint8_t> read_chain(std::uint32_t first, std::uint64_t bytes) const;
    std::uint32_t write_chain(std::span<const std::uint8_t> data);
    void release(std::uint32_t first);
    std::vector<Entry> directory(std::uint32_t first, std::uint32_t count) const;
    std::uint32_t root_count() const;
    std::optional<std::uint32_t> find(std::string_view name) const;
    std::uint32_t append_root_slot();
    void put_root_entry(std::uint32_t index, std::span<const std::uint8_t> entry);
    void check() const;

    std::vector<std::uint8_t> raw_;
    std::uint32_t alloc_offset_ = 0, alloc_end_ = 0;
    std::array<std::uint32_t, 32> ifc_{};
    std::uint32_t next_free_ = 0;
};

std::array<std::uint8_t, 3> ecc128(std::span<const std::uint8_t, 128> chunk);

// Solo partidas de DQ8 PAL y con ficheros coherentes; lanza explicando el motivo.
void require_dq8_pal(const Save &save);
// Número de diario (0 a 29) de "BESLES-53974dq8_N", o nada si el nombre es otro.
std::optional<int> dq8_log(std::string_view save);
std::string dq8_save_name(int log);

// .psu: el volcado de una partida suelta, con sus entradas de directorio.
std::vector<std::uint8_t> to_psu(const Save &save);
Save from_psu(std::span<const std::uint8_t> data);

}
