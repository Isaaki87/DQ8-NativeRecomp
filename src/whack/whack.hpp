// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// WHACK: valores de la partida y trucos. Es la API que usará Adventure Launcher, directamente o por el canal de ficheros del perfil
// (docs/WHACK.md). Todo empieza apagado; sin órdenes no lee ni escribe nada del juego.
// Solo se puede llamar desde el hilo que simula, entre dos campos.
#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace alchemy::whack {

struct Cheats {
    bool infinite_hp = false, infinite_mp = false, max_tension = false, one_hit = false, no_encounters = false;
    int experience = 1, gold = 1;  // 1, 2, 3, 5 o 10
    bool any() const { return infinite_hp || infinite_mp || max_tension || one_hit || no_encounters || experience != 1 || gold != 1; }
    bool operator==(const Cheats &) const = default;
};

struct Order {
    std::string key, value;
    bool is_value = false;  // un valor de la partida; si no, un truco
};
// «clave=valor». Comprueba clave, formato y límites que no dependen de la partida. Lanza explicando el error.
Order parse_order(std::string_view text);

class Whack {
public:
    // `hooks`: si el motor en marcha lleva las funciones envueltas (el nativo). Sin ellas, los trucos que las usan se rechazan.
    Whack(std::span<std::uint8_t> ram, bool hooks);
    ~Whack();
    Whack(const Whack &) = delete;

    bool playing() const;  // hay una partida en memoria, no el título
    // Nada si se ha hecho; si no, el motivo, y no se ha cambiado nada.
    std::optional<std::string> apply(const Order &order);
    std::optional<std::int64_t> value(std::string_view key) const;
    std::vector<std::pair<std::string, std::int64_t>> values() const;
    const Cheats &cheats() const { return cheats_; }
    std::optional<std::string> cheats(const Cheats &wanted);
    bool hooks() const { return hooks_; }
    // Una vez por campo.
    void tick();
    // Si WHACK ha intervenido en la partida que hay en memoria. Lo pone tick() o apply(); la sesión lo borra al volver al título.
    bool touched() const { return touched_; }
    void touched(bool v) { touched_ = v; }

private:
    std::uint32_t u32(std::uint32_t at) const;
    std::int32_t s16(std::uint32_t at) const;
    void put32(std::uint32_t at, std::uint32_t v);
    void put16(std::uint32_t at, std::int32_t v);
    std::span<std::uint8_t> ram_;
    bool hooks_, touched_ = false;
    Cheats cheats_;
};

// Estado en JSON para el lanzador.
std::string report(const Whack &whack, std::string_view id, const std::vector<std::string> &errors, const std::vector<int> &modified_logs);

}
