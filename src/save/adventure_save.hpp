// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Adventure Save: contenedor de estados completos y sus ranuras. No depende del runtime ni toca las partidas del juego.
// Formato, garantías y límites: docs/ADVENTURE_SAVE.md.
#pragma once
#include "util/files.hpp"
#include "util/sha256.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace alchemy::save {

using Hash128 = std::array<std::uint8_t, 16>;
Hash128 hash128(std::span<const std::uint8_t> data);

// Todo lo que debe coincidir para que un estado se pueda restaurar.
struct Identity {
    std::string serial = "SLES-53974";
    std::string region = "PAL";
    std::string runtime;              // versión del runtime que produjo el estado
    std::uint32_t state_version = 0;  // versión de su serialización
    util::Sha256 elf{};
    bool operator==(const Identity &) const = default;
};
// La tarjeta que el juego tenía delante al capturar. El estado guarda su huella, nunca su contenido.
struct CardPrint {
    bool present = false;
    Hash128 hash{};
    bool operator==(const CardPrint &) const = default;
};
CardPrint print_card(const std::vector<std::uint8_t> *image);

struct Info {
    Identity identity;
    CardPrint card;
    std::uint64_t vblank = 0;
    std::int64_t console_clock = 0;  // reloj de consola con el que corría la sesión
    std::int64_t saved_at = 0;       // segundos desde 1970
    std::string profile;
    std::uint64_t raw_bytes = 0, stored_bytes = 0;
};

util::Bytes pack(const Info &info, std::span<const std::uint8_t> state);
// Lee la cabecera y comprueba su integridad, sin descomprimir.
Info inspect(std::span<const std::uint8_t> file);
Info inspect(std::span<const std::uint8_t> head, std::uint64_t file_bytes);  // basta el principio del fichero
// Comprueba todo y devuelve el estado íntegro. Lanza, sin efectos, ante cualquier discrepancia.
util::Bytes unpack(std::span<const std::uint8_t> file, Info &info);

// Motivo por el que el estado no se puede cargar aquí y ahora; nada si se puede. La tarjeta tiene que ser la misma: el
// juego restaurado recuerda su FAT y su lista de diarios, y con otra escribiría encima de partidas posteriores.
std::optional<std::string> refuse_reason(const Info &info, const Identity &here, const CardPrint &card);

// Ranuras de un perfil: "1" a "99", "rapido" y "suspension".
class Slots {
public:
    Slots(std::filesystem::path profile_dir) : dir_(std::move(profile_dir) / "estados") {}
    static bool valid(const std::string &slot);
    std::filesystem::path path(const std::string &slot) const;
    bool exists(const std::string &slot) const;
    // Las numeradas no se sobrescriben sin permiso. "rapido" y "suspension" conservan la copia anterior.
    void store(const std::string &slot, std::span<const std::uint8_t> file, bool overwrite) const;
    util::Bytes read(const std::string &slot) const;
    std::vector<std::string> list() const;

private:
    std::filesystem::path dir_;
};

}
