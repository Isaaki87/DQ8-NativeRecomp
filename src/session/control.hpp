// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Lo que une a la interfaz con la sesión en marcha: pausa y órdenes. La interfaz llama desde su hilo y nunca espera; la sesión atiende cada
// orden con el juego detenido en un punto en el que la máquina se puede guardar o sustituir entera.
#pragma once
#include "launch/config.hpp"
#include "whack/whack.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace alchemy::session {

struct Order {
    enum class Kind { save, load, begin, whack, graphics, finish } kind = Kind::begin;
    std::string slot;                       // guardar y cargar
    bool overwrite = false;
    launch::Start start = launch::Start::new_game;  // empezar: desde el arranque del juego, y el piloto recorre los menús
    std::optional<launch::Aspect> aspect;
    std::string hero_name;
    std::optional<int> log;
    std::vector<std::string> whack;         // «clave=valor»
    launch::Graphics graphics;              // rehacer la parte gráfica con estos ajustes; la partida sigue donde estaba
};
struct Reply {
    Order::Kind kind = Order::Kind::begin;
    bool ok = false;
    std::string error;
    std::string slot;
    std::int64_t saved_at = 0;
};
// La partida que hay en memoria, vista en la pausa.
struct Game {
    bool playing = false, modified = false, hooks = false;
    std::string hero;
    int level = 0, area = -1;
    std::int64_t seconds = -1;
    bool wide = false;
    std::vector<std::pair<std::string, std::int64_t>> values;  // los de WHACK
    whack::Cheats cheats;
    int width = 0, height = 0;              // la imagen que se veía
    std::vector<std::uint32_t> picture;
};

class Control {
public:
    enum class Phase { starting, parked, busy, menus, playing, paused, ended };  // parked: sin partida; menus: el piloto los recorre

    // Interfaz
    Phase phase() const { return phase_.load(); }
    void ask_pause() { pause_ = true; }
    void send(Order o);                     // solo en parked o paused
    void resume(bool talk);                 // solo en paused
    void talk() { talk_ = 6; }              // Start del juego original: hablar con los compañeros
    std::optional<Reply> take_reply();
    std::string failure() const;            // el piloto no ha podido, o por qué ha terminado
    Game game() const;
    std::atomic<int> volume{100}, language{0};
    std::atomic<int> camera{-1};            // qué ejes de la cámara van invertidos (launch::dq8_pal::CameraChoice); la sesión lo cambia si se elige en el menú del juego
    std::atomic<std::uint16_t> rumble{0};
    std::atomic<std::uint64_t> images{0};   // imágenes distintas presentadas
    std::atomic<std::uint32_t> shaders{0}, shaders_total{0};  // sombreadores listos antes de empezar
    std::atomic<bool> skip_shaders{false};  // no esperar más: los que falten se hacen jugando

    // Sesión
    bool pause_wanted() const { return pause_.load(); }
    bool take_talk() { return talk_ > 0 && talk_-- > 0; }
    void enter(Phase p, std::string failure = {});
    void show(Game g);
    std::optional<Order> wait();            // nada: hay que seguir jugando
    void reply(Reply r);

private:
    mutable std::mutex lock_;
    std::condition_variable wake_;
    std::atomic<Phase> phase_{Phase::starting};
    std::atomic<bool> pause_{false};
    std::atomic<int> talk_{0};
    bool resume_ = false;
    std::optional<Order> order_;
    std::optional<Reply> reply_;
    std::string failure_;
    Game game_;
};

}
