// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Une la configuración, el piloto de menús, la tarjeta y Adventure Save con el runtime. Una sesión por proceso.
#pragma once
#include "launch/config.hpp"

#include <string>
#include <vector>

namespace alchemy::gfx { class Window; }
namespace alchemy::save { struct Identity; }

namespace alchemy::session {

struct Event {
    std::uint64_t vblank;
    std::string what;  // "piloto", "estado-guardado", "estado-cargado", "estado-rechazado" o "estado-fallido"
    std::string detail;
};
struct Result {
    bool ok = false;
    std::string error;
    std::uint64_t vblank = 0;
    std::string engine = "interprete";  // o "nativo-" y la variante SIMD
    std::uint64_t vu1_translated = 0, vu1_interpreted = 0;  // llamadas a programas VU1
    std::string graphics = "software";  // o la API y la tarjeta
    std::string audio;  // uso de la SPU2 y, con sonido, cómo ha ido la cola
    std::string state_hash;  // huella del estado completo al terminar
    std::vector<Event> events;
};

// Prepara la tarjeta del perfil (la crea formateada si no existe, salvo con Start::original) y ejecuta hasta que termine.
// Con ventana, se llama desde otro hilo que el de sus mensajes; cerrar la ventana termina la sesión tras guardar lo pendiente.
// Con `control`, empieza en pausa y sin partida, y la interfaz manda (session/control.hpp).
class Control;
Result run(const launch::LaunchConfig &config, gfx::Window *window = nullptr, Control *control = nullptr);
// Con qué tiene que coincidir un estado para que esta configuración lo cargue.
save::Identity identity(const launch::LaunchConfig &config);

}
