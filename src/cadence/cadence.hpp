// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Modo PC: más imágenes por segundo con la simulación PAL intacta. Se pone delante de AlchemyGS y sustituye al bucle del hilo del VU1,
// sin tocar el runtime. Diseño, garantías y límites: docs/CADENCIA_60.md.
#pragma once
#include "depth_lane.hpp"
#include "gfx/gs_host.hpp"
#include "intermediate.hpp"
#include "ps2/gs_observer.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace alchemy::cadence {

struct Options {
    unsigned fps = 60;                // imágenes por segundo como mucho
    bool window = false;              // presenta cada imagen en su instante; el juego tiene que ir a tiempo real y avisar con pace()
    Depth depth = Depth::off;         // DepthHLE (docs/DEPTHHLE.md): experimental
    // ¿Va a leer el juego del GS al acabar la escena que acaba de mandar? Se pregunta desde el hilo del VU1 y es solo un aviso: si se equivoca, la
    // imagen es la misma y como mucho sobra un dibujo o la lectura espera más. Vacío: nadie lo sabe.
    std::function<bool()> expects_read;
    // Laboratorio.
    bool depth_ignore_holes = false;  // control negativo de DepthHLE
    bool blend = true;                // no: mismos instantes, repitiendo la imagen original
    bool verify = false;              // reconstruye la imagen N-1 desde N-2 y N, para compararla con la que dibujó el juego
    bool redraw = false;              // con `verify`: redibuja la N-1 en su propio instante, sin mezclar
    std::filesystem::path images;     // carpeta para las imágenes, o vacío
    std::uint64_t first = 0, last = ~0ull;  // campos entre los que se guardan
    std::string log;                  // una línea por imagen
    bool hash = false;                // huella de cada imagen, para contar repetidas
};

struct Stats {  // con el juego parado
    std::uint64_t scenes = 0, cuts = 0, feedback = 0, mixed = 0, images = 0, drawn = 0, original = 0, matrices = 0, matched = 0, moved = 0, held = 0, still = 0;
    std::uint64_t spared = 0, settled = 0;            // imágenes del juego que no hizo falta dibujar aparte, y las que se debían y hubo que dibujar
    std::uint64_t foreseen = 0, unforeseen = 0, false_alarms = 0;  // primeras lecturas tras un rato sin leer: avisadas, por sorpresa, y avisos sin lectura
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
    DepthReport depth_report() const;  // con el juego parado
    std::uint64_t troubles() const { return troubles_.load(std::memory_order_relaxed); }  // imágenes tarde o renunciadas; desde cualquier hilo
    // Del hilo que emula, en cada campo: cuándo le tocaba empezar. Con eso cada imagen tiene su instante de reloj.
    void pace(std::uint64_t field, std::uint64_t due_ns, bool lost);
    // Del mismo hilo: va a capturar la máquina y tendrá que esperar al render. Hasta que acabe se renuncia a las imágenes de más.
    void urgent(bool on) { urgent_.store(on, std::memory_order_relaxed); }

    void gif(int path, const std::uint8_t *data, std::size_t bytes) override { if (!skipping_) host_.gif(path, data, bytes); }
    void privileged(std::uint32_t address, std::uint64_t value) override;
    void set_crt(std::uint32_t interlace, std::uint32_t mode, std::uint32_t field) override { host_.set_crt(interlace, mode, field); }
    void vblank(bool odd_field) override { host_.vblank(odd_field); }
    bool read_image(std::uint8_t *data, std::uint32_t qwords) override;
    void memory(std::uint8_t *out) override { host_.memory(out); }
    void save(std::vector<std::uint8_t> &out) override { host_.save(out); }
    void load(const std::vector<std::uint8_t> &data) override { host_.load(data); }

private:
    struct Message { std::uint32_t type, arg0, arg1; std::vector<std::uint8_t> data; };
    // Hilo del VU1.
    void vu_loop();
    void fence();
    // Con DepthHLE son dos hilos: uno vacía la cola del juego y contesta las lecturas, y el del VU1 recibe todo de él (depth_lane.cpp).
    void take_loop();
    void handed_loop();
    void offer();
    void handle(const Message &m);
    void chain_done();
    void extras(bool wanted);
    void begin_scene();
    void scene_cost(double ms);
    bool expect(bool lean);
    bool affordable();
    double vu_reserve() const;
    void verify_scene();
    void settle();
    void hurry();
    void run_deferred();
    void replay();
    bool only_mask() const;
    void overlap();
    void analyse();
    bool feeds_back(const std::vector<Message> &show);
    void flush_mask();
    void draw(const Match &m, float t);
    void forget() { have_before_ = have_older_ = false, reading_ = false; }
    void field(std::uint64_t now);
    void mark(std::uint64_t number, std::uint32_t flags, float t = -1);
    bool worth_it(std::uint64_t number) const;
    bool in_time(std::uint64_t number, std::int64_t now) const;
    std::uint64_t at(std::uint64_t number) const { return number * 50; }       // instante de la imagen y del campo en la misma unidad
    std::uint64_t field_at(std::uint64_t field) const { return field * options_.fps; }
    std::int64_t instant_ns(std::uint64_t number) const { return zero_ns_.load(std::memory_order_relaxed) + static_cast<std::int64_t>(number * 1'000'000'000ull / options_.fps); }
    // Hilo de render.
    void present(std::uint64_t number, bool measured);
    void show(std::uint64_t number, std::int64_t instant, std::int64_t due, bool measured);
    void wait_for(std::int64_t due, std::uint64_t number) const;
    double max_margin() const;
    void capture(std::uint64_t number, bool made);
    void take_registers();
    void compare(const std::uint8_t *data, std::uint32_t qwords);

    gfx::GsHost &host_;
    const Options options_;
    std::thread vu_;
    std::vector<Message> group_, show_, deferred_;  // cadena VIF1 en curso; copia a la pantalla; lo que llegó detrás de una imagen aún sin dibujar
    Scene older_, before_, after_;
    bool have_before_ = false, have_older_ = false, broken_ = false;
    bool owed_ = false;   // la imagen `before_` todavía no se ha dibujado: lo hará su primera intermedia, o settle()
    bool done_ = false;   // se debe, pero ya se dibujó una vez: solo falta su imagen, que taparon las de más
    bool read_ = false, waiting_ = false;  // el juego ha leído del GS desde la última escena; las de más esperan a que se le conteste
    bool foreseen_ = false;  // la última escena se dibujó antes de tiempo por un aviso, y la lectura aún no ha llegado
    bool extra_usable_ = false, unread_ = false;
    bool closed_ = false, asked_ = false;  // el juego ha cerrado PATH3 para leer; las de más ya van detrás de la lectura y falta que lo abra
    bool affordable_ = true, streamed_ = false;  // streamed_: lo de group_ ya se ha ejecutado
    bool lean_ = false;         // de group_ solo se guarda el tamaño: no caben imágenes de más y nadie va a leerla
    std::size_t stream_words_ = 0;
    double stream_ms_ = 0;
    bool knows_ = false;        // la imagen que ya estaba en pantalla, a falta de mandarla cuando se conteste la lectura
    std::uint64_t known_ = 0;
    float known_t_ = 0;
    bool burnt_ = false;       // ya se ha perdido algún campo por las imágenes de más
    std::uint64_t tried_ = 0;  // la última escena con imágenes de más
    int rest_ = 0, next_rest_ = 0, fine_ = 0;  // escenas que quedan sin imágenes de más; las del próximo descanso; las seguidas que han cabido
    double scene_ms_ = 0, extra_ms_ = 0;  // lo que cuestan en el VU1 una escena y una imagen de más
    double answer_ms_ = 0;                // lo que pasa desde que acaba la escena hasta que se puede empezar con las de más
    std::chrono::steady_clock::time_point kicked_;
    Match extra_;         // de la última escena hacia la anterior
    std::vector<std::uint32_t> targets_, copied_;
    std::vector<Message> extra_show_, raw_;  // raw_: la escena ya dibujada, a falta de analizarla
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
    // Con el juego leyendo del GS: lo que ocupan la gráfica una escena y una imagen de más, y hasta cuándo tiene trabajo encargado.
    double gpu_seen_ms_ = 0, gpu_scene_ms_ = 0, gpu_extra_ms_ = 0;
    int gpu_extras_ = 0;
    int gpu_refused_ = 0;      // y las que el render no ha querido dibujar
    enum class Answer : int { none, drawn, refused };
    std::atomic<Answer> answer_{Answer::none};  // del render al VU1: qué hizo con las de la última escena
    int refused_rest_ = 0;     // escenas que se descansa si las rechaza todas
    std::int64_t gpu_until_ns_ = 0;

    static constexpr std::uint32_t kRegisters = 64;  // orden al hilo de render: los registros del GS en este punto
    std::unique_ptr<DepthLane> lane_;
    std::mutex hand_lock_;
    std::condition_variable hand_ready_, hand_room_, hand_back_;
    std::deque<Message> handed_;
    std::size_t handed_bytes_ = 0;
    bool returned_ = false, masked_ = false;
    std::vector<std::uint8_t> machine_, registers_;
    std::deque<std::vector<std::uint8_t>> expected_;
    std::uint64_t compared_equal_ = 0, compared_wrong_ = 0;

    bool favoured_ = false;  // del hilo que emula
    std::atomic<std::int64_t> zero_ns_{0}, next_scene_ns_{0};  // el segundo: cuándo llegará la escena siguiente, con el juego leyendo del GS
    std::atomic<std::uint64_t> troubles_{0};
    std::atomic<bool> urgent_{false}, reading_{false}, late_{false}, lost_{false};
    std::atomic<std::uint64_t> hurry_{0};  // las imágenes anteriores a esta no esperan
    std::atomic<double> margin_ms_{4}, cost_ms_{6};
    std::atomic<double> reserve_ms_{6};  // lo que tiene que sobrar para hacer una de más: sube con cada campo perdido por ellas y baja despacio
    Stats stats_;
};

}
