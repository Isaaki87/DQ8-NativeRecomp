// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Invertir la cámara de SLES_539.74 con sus propios datos: ni se toca el mando ni el código del juego, así que los menús, el combate y el
// andar no se enteran. Solo vale para el SHA-256 de dq8_pal.hpp. Cómo se obtuvo cada dirección: docs/CAMARA.md.
//   Primera persona: la opción del propio juego (Misc. > Settings > CAMERA), que además se guarda en el diario.
//   Tercera persona: el juego no la aplica ahí. Cada cámara lleva sus velocidades de giro e inclinación, y basta con cambiarles el signo.
#pragma once
#include <cstdint>
#include <span>

namespace alchemy::launch::dq8_pal {

struct CameraInversion {
    bool horizontal = false, vertical = false;
    bool operator==(const CameraInversion &) const = default;
};

class CameraControl {
public:
    explicit CameraControl(std::span<std::uint8_t> ram) : ram_(ram) {}
    CameraInversion option() const;                // la del juego
    void option(CameraInversion i);
    // Deja el signo de cada cámara como dice `i`. Solo escribe si hace falta y solo en objetos que son, sin duda, cámaras del juego.
    int orient(CameraInversion i);                 // cuántas cámaras se han reconocido

private:
    std::uint32_t u32(std::uint32_t at) const;
    void put(std::uint32_t at, std::uint32_t value);
    std::span<std::uint8_t> ram_;
};

// Quién manda entre lo que eligió el jugador en el lanzador y lo que hay en la partida. Se llama en cada campo, jugando.
class CameraChoice {
public:
    static constexpr int kUnset = -1;              // nunca se ha elegido: vale lo que traiga la partida
    static constexpr int kHorizontal = 1, kVertical = 2;
    void forget() { seen_ = kUnset; }              // otra partida: lo que traiga no es un cambio del jugador
    int tick(CameraControl &camera, int wanted);   // devuelve lo elegido; distinto de `wanted` si se ha cambiado en el menú del juego

private:
    int seen_ = kUnset;                            // lo que se dejó en la partida el campo anterior
    int asked_ = kUnset;
};

}
