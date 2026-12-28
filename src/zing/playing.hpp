// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Lo que el juego cuenta de sí mismo al generador mientras está abierto, por memoria compartida: si va holgado, si algo se ha retrasado y
// qué cinemática se está viendo. El juego solo escribe unos números por campo; nunca espera al generador.
#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace alchemy::zing {

struct Health {
    std::uint64_t beat_ns = 0;      // reloj monótono del último campo
    std::uint32_t fields = 0;
    std::uint32_t troubles = 0;     // campos perdidos, silencios del audio e imágenes tarde o renunciadas, acumulados
    float slack_ms = 20;            // lo que le sobró al hilo que emula, de los 20 ms de cada campo; el peor del último medio segundo
    float sound = 1;                // sonido en cola respecto a lo que se intenta mantener
    bool movie = false;             // hay una cinemática en pantalla
    bool wide = false;              // el juego está en 16:9: usa las cinemáticas «_W»
    char last[24] = "";             // la última que se ha visto
};

// Lo crea el juego.
class Playing {
public:
    Playing();
    ~Playing();
    Playing(const Playing &) = delete;
    Playing &operator=(const Playing &) = delete;
    // En cada campo, desde el hilo que emula.
    void field(std::uint64_t now_ns, double slack_ms, std::uint64_t troubles, double sound, bool movie, bool wide, const std::string &last);

    static bool now();                      // hay una partida abierta
    static std::optional<Health> health();  // lo último que contó
private:
    void *mutex_ = nullptr, *map_ = nullptr, *view_ = nullptr;
    float worst_ = 20, previous_ = 20;
    std::uint32_t fields_ = 0;
};

// Arranca `alchemy_zing` acompañando a la partida: otro proceso, sin ventana y con la prioridad más baja. Termina solo cuando se cierra el juego.
bool accompany(const std::filesystem::path &iso, const std::filesystem::path &store, int height, int fps, const std::string &aspect, const std::string &profile, bool on_battery, std::string &error);

}
