// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// El atajo de las lecturas de profundidad: la lista exacta del juego se ejecuta aparte, en la segunda instancia del VU1, y va a DepthHLE en
// vez de a la gráfica. El hilo que vacía la cola del juego ejecuta el VU1 y otro lee los paquetes que salen, a la vez: el juego espera a los
// dos, y por separado serían una espera detrás de otra. Duermen mientras el juego no lee, y entonces no cuestan nada.
#pragma once
#include "hle/depth_hle.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace alchemy::cadence {

enum class Depth { off, on, check };  // check, del laboratorio: calcula la respuesta, contesta el camino normal y se comparan

struct DepthReport {
    std::uint64_t asked = 0;       // lecturas del juego
    std::uint64_t answered = 0;    // contestadas aquí
    std::uint64_t refused = 0;     // despierto, pero sin poder asegurarla: respaldo exacto
    std::uint64_t rehearsed = 0;   // despierto, pero ensayando: también el respaldo
    std::uint64_t asleep = 0;      // dormido: camino normal, y despierta
    std::uint64_t wakes = 0, failed_wakes = 0;
    std::uint64_t equal = 0, wrong = 0;  // con Depth::check
    double vu_ms = 0;              // VU1, VIF1 y lectura de paquetes de la lista exacta
    std::vector<float> waits;      // ms desde que se recoge la petición hasta que tiene respuesta
    coregs::hle::DepthStats core;
};

class DepthLane {
public:
    explicit DepthLane(bool ignore_holes);
    ~DepthLane();
    bool awake() const { return awake_; }
    void sleep();
    // `machine`: VIF1 y VU1 de la primera instancia, tras la misma lectura en la que están los registros del GS.
    bool wake(const std::vector<std::uint8_t> &machine, bool path3_masked, const std::vector<std::uint8_t> &registers);
    // Mientras ensaya, los mensajes se guardan y se ejecutan después de pasar la lectura: aquí se tarda lo que una escena, y el camino normal
    // no puede ir detrás.
    void feed(std::uint32_t type, std::uint32_t arg0, std::uint32_t arg1, const std::uint8_t *data, std::uint32_t bytes);
    bool answer(std::uint8_t *out, std::uint32_t qwords);
    // Recién despierto, o tras no poder asegurar una, la lectura va ya al camino normal y aquí se calcula aparte, sin que nadie espere.
    // Vuelve a contestar en cuanto un ensayo sale bien.
    bool trusted() const { return trusted_; }
    void rehearse(std::uint32_t qwords);
    bool wants_to_wake();  // una lectura con esto dormido
    const coregs::hle::DepthStats &core() { return drain(), depth_.stats(); }
    DepthReport report;

private:
    struct Kept { std::uint32_t type, arg0, arg1; std::vector<std::uint8_t> data; };
    void run(std::uint32_t type, std::uint32_t arg0, std::uint32_t arg1, const std::uint8_t *data);
    void catch_up();
    std::vector<Kept> kept_;
    std::size_t kept_bytes_ = 0;
    using Chunk = std::vector<std::uint8_t>;  // paquetes seguidos, cada uno con 16 bytes delante: camino y tamaño. Camino 0: un ensayo; 4: soltar la memoria
    void packet(int path, const std::uint8_t *data, std::size_t bytes);
    void send();
    void drain();  // hasta que el otro hilo haya leído todo; después, DepthHLE es de quien llama
    void read_loop();

    coregs::hle::DepthHle depth_;
    Chunk chunk_;
    std::mutex lock_;
    std::condition_variable ready_, room_;
    std::deque<Chunk> chunks_, empty_;
    std::size_t queued_ = 0;
    bool busy_ = false, stop_ = false;
    std::thread reader_;
    std::atomic<bool> awake_{false};  // lo consulta también el que reparte las imágenes
    int fields_ = 0;    // campos sin lecturas
    std::atomic<int> refusals_{0};  // seguidas
    std::atomic<bool> trusted_{false};
    std::vector<std::uint8_t> trial_;
    int rest_ = 0;      // lecturas que se dejan pasar antes de volver a probar
};

}
