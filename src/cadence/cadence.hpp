// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Modo PC: más imágenes por segundo con la simulación PAL intacta. Se pone delante de AlchemyGS y sustituye al bucle del hilo del VU1,
// sin tocar el runtime. Diseño, garantías y límites: docs/CADENCIA_60.md.
#pragma once
#include "gfx/gs_host.hpp"
#include "intermediate.hpp"
#include "ps2/gs_observer.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace alchemy::cadence {

struct Options {
    unsigned fps = 60;                // imágenes por segundo como mucho
    bool window = false;              // presenta cada imagen en su instante; el juego tiene que ir a tiempo real y avisar con pace()
    // Laboratorio.
    bool blend = true;                // no: mismos instantes, repitiendo la imagen original
    bool verify = false;              // reconstruye la imagen N-1 desde N-2 y N, para compararla con la que dibujó el juego
    bool redraw = false;              // con `verify`: redibuja la N-1 en su propio instante, sin mezclar
    std::filesystem::path images;     // carpeta para las imágenes, o vacío
    std::uint64_t first = 0, last = ~0ull;  // campos entre los que se guardan
    std::string log;                  // una línea por imagen
    bool hash = false;                // huella de cada imagen, para contar repetidas
};

struct Stats {  // con el juego parado
    std::uint64_t scenes = 0, cuts = 0, mixed = 0, images = 0, drawn = 0, original = 0, matrices = 0, matched = 0, moved = 0, held = 0, still = 0;
    std::uint64_t spared = 0, settled = 0;            // imágenes del juego que no hizo falta dibujar aparte, y las que se debían y hubo que dibujar
    std::uint64_t dropped_vu = 0, dropped_render = 0; // intermedias a las que se renunció antes del VU1 y antes del GS
    double match_ms = 0, worst_match_ms = 0, blend_ms = 0;
    std::uint64_t distinct = 0, repeated = 0;
    std::uint64_t shown = 0, late = 0;                // presentadas, y tras su instante por más de 2 ms
    double worst_late_ms = 0, margin_ms = 0;  // margen: lo que cada imagen se muestra después del instante que representa
    std::vector<float> gaps, margins;                 // ms entre presentaciones; margen de cada una
};

class Cadence final : public ps2::gs::Observer {
public:
    Cadence(gfx::GsHost &host, const Options &options);
    ~Cadence() override;
    void start();  // después de GsHost::start() con dos hilos: el del VU1 lo pone este
    void stop();
    Stats stats() const { return stats_; }
    std::uint64_t troubles() const { return troubles_.load(std::memory_order_relaxed); }  // imágenes tarde o renunciadas; desde cualquier hilo
    // Del hilo que emula, en cada campo: cuándo le tocaba empezar. Con eso cada imagen tiene su instante de reloj.
    void pace(std::uint64_t field, std::uint64_t due_ns);
    // Del mismo hilo: va a capturar la máquina y tendrá que esperar al render. Hasta que acabe se renuncia a las imágenes de más.
    void urgent(bool on) { urgent_.store(on, std::memory_order_relaxed); }

    void gif(int path, const std::uint8_t *data, std::size_t bytes) override { if (!skipping_) host_.gif(path, data, bytes); }
    void privileged(std::uint32_t address, std::uint64_t value) override;
    void set_crt(std::uint32_t interlace, std::uint32_t mode, std::uint32_t field) override { host_.set_crt(interlace, mode, field); }
    void vblank(bool odd_field) override { host_.vblank(odd_field); }
    bool read_image(std::uint8_t *data, std::uint32_t qwords) override { return host_.read_image(data, qwords); }
    void memory(std::uint8_t *out) override { host_.memory(out); }
    void save(std::vector<std::uint8_t> &out) override { host_.save(out); }
    void load(const std::vector<std::uint8_t> &data) override { host_.load(data); }

private:
    struct Message { std::uint32_t type, arg0, arg1; std::vector<std::uint8_t> data; };
    // Hilo del VU1.
    void vu_loop();
    void handle(const Message &m);
    void chain_done();
    void verify_scene();
    void settle();
    void hurry();
    void run_deferred();
    void replay();
    void draw(const Match &m, float t);
    void forget() { have_before_ = have_older_ = false; }
    void field(std::uint64_t now);
    void mark(std::uint64_t number, std::uint32_t flags, float t = -1);
    bool worth_it(std::uint64_t number) const;
    std::uint64_t at(std::uint64_t number) const { return number * 50; }       // instante de la imagen y del campo en la misma unidad
    std::uint64_t field_at(std::uint64_t field) const { return field * options_.fps; }
    std::int64_t instant_ns(std::uint64_t number) const { return zero_ns_.load(std::memory_order_relaxed) + static_cast<std::int64_t>(number * 1'000'000'000ull / options_.fps); }
    // Hilo de render.
    void present(std::uint64_t number, bool measured);
    void capture(std::uint64_t number, bool made);

    gfx::GsHost &host_;
    const Options options_;
    std::thread vu_;
    std::vector<Message> group_, show_, deferred_;  // cadena VIF1 en curso; copia a la pantalla; lo que llegó detrás de una imagen aún sin dibujar
    Scene older_, before_, after_;
    bool have_before_ = false, have_older_ = false, broken_ = false;
    bool owed_ = false;   // la imagen `before_` todavía no se ha dibujado: lo hará su primera intermedia, o settle()
    bool flat_ = true;    // sin escena 3D en curso: menús, vídeos y cargas
    std::uint64_t now_ = 0, kick_ = 0, scene_end_ = 0, next_ = 0, interval_ = 2;
    std::vector<std::uint32_t> words_;
    std::ofstream log_;

    bool skipping_ = false;
    std::uint64_t last_hash_ = 0, last_shown_ns_ = 0;
    std::ofstream image_log_;
    std::array<double, 32> delays_{};  // lo que tardó en estar lista cada una de las últimas imágenes, en ms desde su instante
    std::size_t delay_at_ = 0;
    std::int64_t begun_ns_ = 0;

    bool favoured_ = false;  // del hilo que emula
    std::atomic<std::int64_t> zero_ns_{0};
    std::atomic<std::uint64_t> troubles_{0};
    std::atomic<bool> urgent_{false};
    std::atomic<std::uint64_t> hurry_{0};  // las imágenes anteriores a esta no esperan
    std::atomic<double> margin_ms_{4}, cost_ms_{6};
    Stats stats_;
};

}
