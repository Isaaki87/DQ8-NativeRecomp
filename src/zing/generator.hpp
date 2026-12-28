// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// ZING Adaptive Cache: genera las cinemáticas restauradas por bloques, en el orden en que salen en el juego. Se puede cortar en cualquier
// momento y sigue por donde iba; lo que ya está hecho no se repite. Con el juego abierto, espera.
#pragma once
#include "zing/infer.hpp"
#include "zing/store.hpp"

#include <atomic>
#include <functional>

namespace alchemy::zing {

// Mismo modelo y mismo resultado en los tres: solo cambia cuánto descansa la GPU entre imágenes. Automático: eco con batería.
enum class Profile { automatic, eco, balanced, turbo };

struct Order {
    std::filesystem::path iso, store, tools;    // tools: bibliotecas y modelos
    int height = 1080, fps = 25;
    std::string aspect = "16:9";                // o «4:3», o «todas», o «juego»: el que use la partida
    std::vector<std::string> only;              // nombres sueltos; vacío, todas
    bool cpu = false;
    std::string adapter;                        // parte del nombre de la GPU
    int threads = 0;                            // con la CPU; 0, la mitad de los núcleos
    Profile profile = Profile::automatic;
    std::uint64_t limit = 15'000'000'000;       // lo que puede ocupar la carpeta
    std::uint32_t most = 0;                     // imágenes por cinemática, para probar; 0, todas
    std::uint32_t leading = 0;                  // solo las primeras N del orden; 0, todas
    bool even_playing = false;                  // no esperar aunque el juego esté abierto; solo para medir
    // Acompaña a una partida: solo trabaja con lo que al juego le sobra, empieza por lo que viene después de lo último visto y acaba con ella.
    bool accompany = false;
    bool on_battery = false;                    // acompañando, trabajar también sin enchufe
};

struct Status {
    std::string movie, state;                   // state: «generando», «esperando al juego», «esperando a cargar la bateria», «el juego necesita el equipo», «hay una cinematica en pantalla», «falta memoria»
    std::uint64_t done = 0, total = 0;          // imágenes de todo el encargo, a la cadencia de salida
    double fps = 0, seconds_left = 0;           // con lo medido hasta ahora
    std::uint64_t bytes = 0, bytes_total = 0;   // ocupado por este encargo, y estimación al acabar
    double duty = 1, temperature = 0;
};

struct Outcome { std::uint64_t made = 0, reused = 0, present = 0; std::uint32_t blocks = 0; double seconds = 0, busy_seconds = 0; std::uint32_t pauses = 0; bool cancelled = false; std::string stopped; std::string device, model; };

// Las cinemáticas de un encargo, en el orden de la aventura. Con `seen`, la última vista, van primero las que quedan por delante.
std::vector<Movie> choose(const Movies &movies, const Order &order, const std::string &seen = {});

struct Estimate { std::uint64_t pictures = 0, missing = 0, bytes = 0; };
Estimate estimate(const Movies &movies, const Store &store, const Order &order);

// Lo que conviene tener hecho antes de empezar una aventura para que, generando después `rate` imágenes originales por segundo de juego, ninguna
// llegue tarde: cuántas de la cola, cuántas imágenes les faltan, y el mínimo estricto de imágenes si la última se acaba jugando.
struct Start { std::uint32_t movies = 0, missing = 0, least = 0; };
Start start_block(const Movies &movies, const Store &store, const Order &order, double rate);

Outcome generate(const Order &order, const std::atomic<bool> &cancel, const std::function<void(const Status &)> &report);

}
