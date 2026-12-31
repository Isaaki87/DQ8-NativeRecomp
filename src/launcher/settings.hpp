// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Lo que el jugador elige, en config/launcher.conf. Un valor que no se entienda vuelve al de fábrica; nada de esto impide arrancar.
#pragma once
#include "launcher/version.hpp"
#include "launch/config.hpp"
#include "launcher/language.hpp"

#include <optional>

namespace alchemy::launcher {

enum class Display { fullscreen, borderless, window };
enum class IconChoice { automatic, xbox, playstation, nintendo, keyboard };

struct Settings {
    std::optional<Language> language;  // vacío: el de Windows
    bool enhanced = false;
    int fps = 60;
    bool hd_text = true;
    Display display = Display::borderless;
    int output = 0;                    // altura en líneas; 0, la del monitor
    bool wide = true;                  // aventuras nuevas
    launch::GpuApi api = launch::GpuApi::automatic;
    int scale = 1;
    launch::Filter filter = launch::Filter::lanczos;
    bool vsync = true;
    int volume = 100;
    bool menu_music = true;
    int movies = 0;                    // 0, 720, 1080 o 2160
    int movies_fps = 25;
    int background = 0;                // no, eco, equilibrado, turbo
    bool on_battery = false;
    IconChoice icons = IconChoice::automatic;
    bool vibration = true;
    bool camera_x = false, camera_y = false;  // invertidas
    bool camera_chosen = false;        // mientras no, vale lo que traiga la partida: el juego ya tenía esta opción en su menú
    bool classic_start = false;
    bool show_fps = false;
    bool welcomed = false;             // ya se ha explicado cómo abrir la pausa
    bool legal = false;                // aviso legal aceptado
    std::string iso;                   // vacío: la carpeta ISO
    std::string theme = "aventura";
    std::string releases = kReleases;  // de dónde leer las versiones publicadas; al cargar, vacío pasa a ser kReleases

    static Settings load(const std::filesystem::path &file, std::vector<std::string> &notes);
    void save(const std::filesystem::path &file) const;
    bool operator==(const Settings &) const = default;
};

}
