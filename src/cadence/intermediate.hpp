// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Modo PC. Dados los envíos al VIF1 de dos imágenes seguidas del juego, construye el envío de un instante intermedio: la misma
// geometría original con las matrices (cámara, objetos y huesos) en la posición que les toca. No mezcla píxeles ni inventa contenido.
// No depende del runtime ni del juego: solo del formato del VIF. Diseño: docs/CADENCIA_60.md.
#pragma once
#include <cstdint>
#include <span>
#include <vector>

namespace alchemy::cadence {

struct Command {
    std::uint32_t code = 0, at = 0, words = 0;  // orden, primera palabra de sus datos y cuántas son
    std::uint64_t key = 0;
    bool matrix = false;
};

struct Scene {
    std::vector<std::uint32_t> words;
    std::vector<Command> commands;
    std::vector<std::uint32_t> interrupts;  // posiciones de las órdenes con bit de interrupción
    void parse();
    bool drawn() const { return draws >= 8; }  // tiene una escena 3D; menús y vídeos no llegan
    std::uint32_t draws = 0;
    // Qué imágenes usan como textura los paquetes directos y sobre cuáles dibujan: base y ancho, como en TEX0.
    struct Source {
        std::uint32_t texture, frame;
        bool operator==(const Source &) const = default;
    };
    std::vector<Source> sources;
    // Dibuja lo que hay en pantalla sobre el búfer de trabajo: el efecto se alimenta de la imagen anterior.
    bool feeds(const std::vector<std::uint32_t> &shown, const std::vector<std::uint32_t> &work) const;
};

// Dónde escribe un envío GIF y qué lee, en las mismas unidades.
void frame_targets(const std::uint32_t *words, std::uint32_t count, std::vector<std::uint32_t> &out, std::vector<std::uint32_t> &read);

struct Pair {
    std::uint32_t old_at, new_at, words;
    bool screen;    // paquete GIF directo: solo se mezclan coordenadas de pantalla
};

struct Match {
    std::vector<Pair> pairs;      // por posición en la imagen anterior
    std::uint32_t matrices = 0, matched = 0, moved = 0, held = 0, edits = 0;
    bool cut = false;  // cambio de plano o escenas sin relación: no se interpola
    double ms = 0;
};

Match match(const Scene &before, const Scene &after);
// `out` queda con el envío del instante `t` entre `before` (0) y `after` (1), completado con NOP hasta un cuarteto entero. Parte de
// `before`, que es lo que el juego enseñaría en ese momento: lo que no tiene pareja (texto,
// efectos nuevos) se queda como estaba, y lo que entra en cuadro aparece cuando lo enseña el juego.
void blend(const Scene &before, const Scene &after, const Match &m, float t, std::vector<std::uint32_t> &out);

}
