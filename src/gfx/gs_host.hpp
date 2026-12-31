// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Conecta el runtime con AlchemyGS por hardware. Sustituye al rasterizador de software y presenta con su propio reloj.
//
// Hilos: el que emula, el de VU1 (opcional) y el de render. Todo lo que toca la GPU ocurre en el de render, que recibe el
// tráfico GS en el orden del juego. La presentación va a 60 Hz desde ese hilo y nunca frena a la simulación.
#pragma once
#include "launch/config.hpp"
#include "ps2/gs_observer.hpp"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace coregs { class Renderer; }
namespace alchemy::zing { class Player; struct PlayerStats; }
namespace alchemy::text { class KazingText; }

namespace alchemy::gfx {

class Window;

struct Counters {  // acumulados desde el arranque, legibles desde cualquier hilo
    double gs_ms = 0;            // CPU del hilo de render atendiendo al GS
    double present_ms = 0;       // CPU del hilo de render presentando
    double gpu_ms = 0;           // GPU ocupada (marcas de tiempo)
    double gpu_wait_ms = 0;      // CPU esperando a la GPU
    std::uint64_t readback_pixels = 0, texture_bytes = 0;
    std::uint64_t fields = 0, presents = 0, repeats = 0;
};

struct Picture { int width = 0, height = 0; std::vector<std::uint32_t> pixels; };  // RGBA

class GsHost final : public ps2::gs::Observer {
public:
    GsHost(const launch::Graphics &options, Window *window);
    ~GsHost() override;

    // Arranca los hilos y se instala en el runtime. Después de ps2::boot() no hace falta nada más.
    bool start(std::string &error);
    // Con el juego ya parado y lo que hubiera que guardar, guardado.
    void stop();

    // Relación de aspecto con la que se muestra. Desde cualquier hilo.
    void set_wide(bool wide) { wide_ = wide; }

    const std::string &api() const { return api_; }
    const std::string &device() const { return device_; }
    Counters counters() const;
    std::string text_report() const;      // qué ha hecho Kazing Text; con el hilo de render parado o desde él
    coregs::Renderer *renderer() { return renderer_.get(); }  // solo en el hilo de render
    // Antes de start(), que no vuelve hasta que están: los sombreadores de esta API y escala. Con `skip`, el resto se compila jugando, como
    // sin esto. `progress` se llama desde el hilo de render con los que hay y los que son.
    void prepare_shaders(std::function<void(std::size_t, std::size_t)> progress, const std::atomic<bool> &skip) { progress_ = std::move(progress), skip_ = &skip; }
    void movies(zing::Player *player) { player_ = player; }  // antes de start(); vive más que el anfitrión
    // Modo PC: la cadencia decide qué imagen se enseña y cuándo (src/cadence). Los dos primeros, solo en el hilo de render.
    bool compose(double field = -1);                       // la imagen que hay ahora en el GS queda lista para enseñarse; no, si no hay dónde
    void show_image(std::uint64_t id);
    // Del hilo de render: `show` se ejecuta en `due_ns`, y hasta entonces se sigue dibujando lo que llegue. Una como mucho.
    void later(std::uint64_t due_ns, std::function<void()> show) { later_ns_ = due_ns, later_ = std::move(show); }
    std::uint64_t later_due() const { return later_ ? later_ns_ : 0; }
    void show_later() { if (later_) std::exchange(later_, nullptr)(); }
    // Entre imágenes, repetir la última a 60 Hz como en Modo original. Con la gráfica parada a ratos, el controlador baja su frecuencia
    // al mínimo y tarda más en contestar al juego cuando este lee de ella.
    void repeat(bool on) { repeat_.store(on, std::memory_order_relaxed); }
    std::atomic<bool> repeat_{false};
    std::function<void(std::size_t, std::size_t)> progress_;
    const std::atomic<bool> *skip_ = nullptr;
    void finish();                        // para el hilo de render y espera; stop() sigue haciendo falta
    // Diagnóstico: aviso de cada presentación, con su instante y qué se enseñó (el campo, o el número de imagen en Modo PC).
    void on_shown(std::function<void(std::uint64_t ns, std::uint64_t id)> f) { shown_ = std::move(f); }  // antes de start()
    Picture picture();  // la imagen que se está viendo, a resolución interna; desde el hilo que simula. Vacía si no se puede
    std::string failure() const { return failed_.load() ? error_ : std::string(); }

    // ps2::gs::Observer, en el hilo de render.
    void gif(int path, const std::uint8_t *data, std::size_t bytes) override;
    void privileged(std::uint32_t address, std::uint64_t value) override;
    void set_crt(std::uint32_t interlace, std::uint32_t mode, std::uint32_t field) override;
    void vblank(bool odd_field) override;
    bool read_image(std::uint8_t *data, std::uint32_t qwords) override;
    void memory(std::uint8_t *out) override;
    void save(std::vector<std::uint8_t> &out) override;
    void load(const std::vector<std::uint8_t> &data) override;

private:
    void render_loop();
    bool open(std::string &error);
    void fail(std::string why);
    void check_gpu();  // lanza si la GPU ha fallado: su memoria ya no vale
    void show();
    void adapt();  // tamaño y aspecto de la ventana
    void capture_image(std::uint64_t frame);
    void take();
    std::mutex picture_lock_;
    std::condition_variable picture_ready_;
    std::atomic<bool> wanted_{false};
    Picture picture_;

    const launch::Graphics options_;
    Window *window_;
    std::vector<std::uint8_t> font_;
    std::unique_ptr<text::KazingText> text_;  // vive más que el renderizador
    std::unique_ptr<coregs::Renderer> renderer_;
    std::thread render_, vu_;
    std::string api_, device_, error_;
    std::atomic<int> ready_{0};  // 1 listo, -1 no arranca
    std::atomic<bool> stop_{false}, failed_{false}, wide_{false};
    bool shown_wide_ = false;
    std::uint64_t fail_at_ = 0;  // ALCHEMY_PRUEBA_FALLO_GPU: campo en el que simular un fallo
    std::uint32_t width_ = 0, height_ = 0;
    std::atomic<double> gs_ms_{0}, present_ms_{0}, gpu_ms_{0}, gpu_wait_ms_{0};
    std::atomic<std::uint64_t> readback_{0}, textures_{0}, fields_{0}, presents_{0}, repeats_{0};
    bool fresh_ = false;
    bool track(double field);
    bool give(double field);
    zing::Player *player_ = nullptr;
    const std::uint32_t *given_ = nullptr;  // la restaurada del último campo; vale hasta la siguiente
    std::uint32_t given_w_ = 0, given_h_ = 0;
    bool movie_ = false;           // se está enseñando una cinemática restaurada
    double field_ns_ = 0;          // Modo original: instante del campo 0, suavizado
    bool gap_ = true;              // con la cadencia de 60, la última presentación no tenía restaurada
    std::uint64_t ready_id_ = 0, later_ns_ = 0;
    std::function<void()> later_;
    std::function<void(std::uint64_t, std::uint64_t)> shown_;
};

}
