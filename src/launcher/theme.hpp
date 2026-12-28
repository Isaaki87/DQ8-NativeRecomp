// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Aspecto del lanzador, en temas/<nombre>/tema.conf: se cambia sin recompilar (docs/ADVENTURE_LAUNCHER.md).
#pragma once
#include "launcher/canvas.hpp"

#include <vector>

namespace alchemy::launcher {

struct Theme {
    std::string name;
    std::filesystem::path logo, background, font;  // vacías o ausentes: rótulo y mapa propios
    std::string music = "wav\\bgm\\bg_002.mwv";     // pista del disco del usuario; vacía, sin música
    double music_volume = 0.7, music_in = 2.5, music_out = 1.2;  // segundos de entrada y de salida
    double cycle = 120;                            // segundos en dar una vuelta
    float zoom = 1.1f, center = 0.5f;              // anchura del fondo en pantallas, y altura que se ve
    float logo_top = 0.035f, logo_height = 0.36f, logo_width = 0.62f;  // de la ventana, como mucho
    float menu_top = 0.43f;
    double fade = 0.16, slide = 22, boot_fade = 0.9;
    Color veil{0.03f, 0.03f, 0.06f, 0.30f}, veil_menu{0.02f, 0.02f, 0.05f, 0.55f};
    Color panel_top{0.075f, 0.105f, 0.215f, 0.88f}, panel_bottom{0.035f, 0.055f, 0.125f, 0.92f};
    Color gold_light{0.98f, 0.86f, 0.55f, 1}, gold{0.83f, 0.64f, 0.27f, 1}, gold_dark{0.45f, 0.30f, 0.09f, 1};
    Color text{0.92f, 0.90f, 0.84f, 1}, text_dim{0.60f, 0.61f, 0.66f, 1}, text_selected{1.0f, 0.95f, 0.78f, 1}, title{0.96f, 0.82f, 0.48f, 1};
    Color warning{0.96f, 0.72f, 0.36f, 1};
    Color selection{0.98f, 0.76f, 0.30f, 0.26f};
    Color blade{0.99f, 0.90f, 0.62f, 1}, grip{0.80f, 0.55f, 0.18f, 1};
};

// Si falta el fichero, o algo dentro no se entiende, vale lo de aquí. Las rutas son relativas a `root`.
Theme load_theme(const std::filesystem::path &root, const std::string &name, std::vector<std::string> &notes);
// Mapa inventado, en sepia y continuo a lo ancho: el fondo cuando no hay otro.
void own_map(std::vector<std::uint32_t> &rgba, int &width, int &height);

}
