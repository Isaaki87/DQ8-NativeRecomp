// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Enseña la cinemática restaurada en lugar de la que compone el GS, sin tocar el juego: ni su vídeo, ni su sonido, ni su reloj.
//
// Cómo sabe qué enseñar: los sectores que lee el juego dicen qué cinemática es, y la imagen del GS, comparada con la original
// descodificada aquí, dice por dónde va. De esa comparación salen también los fundidos y los textos que el juego pone encima, que se
// conservan. Si algo no casa (se ha saltado el vídeo, falta un bloque o está dañado) se ve la imagen del GS, como siempre.
#pragma once
#include "zing/clip.hpp"
#include "zing/mpeg2.hpp"
#include "zing/store.hpp"

#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace alchemy::zing {

struct Placement { double x = 0, y = 0; };  // dónde coloca el juego el vídeo: desplazamiento en píxeles y líneas del original

struct PlayerStats {
    std::uint64_t watched = 0;    // campos comparados
    std::uint64_t matched = 0;    // campos en los que se reconoció la imagen
    std::uint64_t restored = 0;   // imágenes restauradas enseñadas
    std::uint64_t missing = 0;    // reconocidas, pero sin versión restaurada a tiempo
    double track_ms = 0, worst_track_ms = 0, compose_ms = 0, worst_compose_ms = 0;
    double prepare_ms = 0, worst_prepare_ms = 0;  // por imagen, en el hilo que las prepara
    std::uint64_t prepared = 0;
    std::uint32_t relapses = 0;   // veces que, ya empezada, se volvió a la original
    double late_ms = 0;           // lo más que ha tardado una cinemática en verse restaurada desde que se reconoce
    std::uint32_t damaged = 0;    // bloques que faltaban o no valían
    std::string movies;           // las que se han enseñado
};

class Player {
public:
    Player(const std::filesystem::path &iso, const std::filesystem::path &store, int height, int fps, Placement placement);
    ~Player();
    void on_read(std::uint32_t sector);  // del hilo que emula
    // Lo demás, del hilo de render.
    bool watching() const { return movie_.load(std::memory_order_relaxed) >= 0; }  // merece la pena comparar
    // La imagen que acaba de componer el GS en el campo `field`. Sí, si hay una restaurada que la sustituya.
    bool track(const std::uint32_t *pixels, std::uint32_t width, std::uint32_t height, double field);
    // La que toca en ese instante, medido en campos; nada si no está lista. Vale hasta la llamada siguiente.
    const std::uint32_t *picture(double field, int &width, int &height);
    std::int64_t position() const { return locked_ ? shown_ : -1; }  // la última enseñada, a la cadencia restaurada
    void display(int width, int height) { display_w_ = width, display_h_ = height; }  // a qué tamaño se ve: no se entrega más de lo que cabe
    std::string last() const { const int m = movie_.load(std::memory_order_relaxed), l = m >= 0 ? m : last_.load(std::memory_order_relaxed); return l >= 0 ? movies_.list()[static_cast<std::size_t>(l)].name : std::string(); }  // la última que ha leído el juego
    int fps() const { return fps_.load(std::memory_order_relaxed); }
    bool repeated() const { return repeated_; }  // la última picture() es la misma imagen, sin nada distinto encima
    PlayerStats stats();

private:
    static constexpr int kSide = 512, kCells = 32;
    using Thumb = std::array<float, kCells * kCells>;
    struct Original { std::shared_ptr<const Picture> picture; std::shared_ptr<const std::vector<std::uint32_t>> placed; Thumb thumb; };
    struct Restored { int width = 0, height = 0; std::vector<std::uint32_t> pixels; };
    struct Fit { bool good = false, flat = false; float gain = 1, bias = 0, error = 1e9f; };

    struct Opened;
    std::unique_ptr<Opened> open(const Index &index, const Block &block) const;
    void work();
    void retire(std::map<std::uint32_t, std::shared_ptr<Restored>>::iterator it);
    void compose(const std::uint32_t *from, int width, int height);
    std::shared_ptr<const std::vector<std::uint32_t>> place(const Picture &p) const;  // el original donde lo pinta el juego, 512x512
    static void shrink(const std::uint32_t *pixels, Thumb &thumb);
    static Fit fit(const Thumb &original, const Thumb &shown);
    void unlock() { locked_ = plain_ = false; }
    void overlay(const std::uint32_t *pixels);

    const std::filesystem::path iso_;
    Store store_;
    const int height_, asked_fps_;
    std::atomic<int> last_{-1}, display_w_{0}, display_h_{0};
    std::atomic<int> fps_{25};                   // la de la cinemática abierta: sin versión a 60 se usa la restaurada a 25
    const Placement placement_;
    Movies movies_;
    std::atomic<int> movie_{-1};
    std::atomic<std::uint32_t> offset_{0};       // último sector leído dentro de la cinemática
    std::atomic<std::uint64_t> reads_{0};

    std::mutex mutex_;
    std::condition_variable wake_;
    std::thread worker_;
    bool stop_ = false;
    // Con el cerrojo.
    int open_ = -1;                              // cinemática que tiene preparada el hilo de trabajo
    bool available_ = false;                     // y si hay algo restaurado de ella
    std::uint32_t total_ = 0;                    // imágenes originales
    std::uint32_t first_ = 0;                    // número de originals_[0]
    std::deque<Original> originals_;
    std::map<std::uint32_t, std::shared_ptr<Restored>> ready_;  // por número a la cadencia restaurada
    std::vector<std::shared_ptr<Restored>> spare_;  // memoria ya reservada
    std::uint32_t want_ = 0;                     // original por la que va la reproducción
    bool search_ = false;                        // perdida: buscar alrededor de lo que está leyendo el disco
    std::uint32_t damaged_ = 0;
    std::uint64_t prepared_ = 0;
    double prepare_ms_ = 0, worst_prepare_ms_ = 0;

    // Hilo de render.
    bool locked_ = false;
    double base_ = 0;                            // campo en el que se ve la imagen 0
    int base_movie_ = -1;                        // y de qué cinemática es ese dato
    std::uint32_t lost_ = 0;
    std::uint64_t reads_seen_ = 0;
    double idle_since_ = 0;
    std::int64_t shown_ = -1;
    Fit now_;
    std::shared_ptr<const std::vector<std::uint32_t>> original_;
    std::array<bool, kCells * kCells> busy_{};
    std::vector<std::int16_t> rest_;             // lo que el juego añade encima, 512x512 con cuatro componentes
    std::vector<std::int16_t> line_;
    int showing_ = -1;                           // la cinemática de la que ya se ha visto alguna restaurada
    int known_ = -1;
    double known_since_ = 0;
    bool dropped_ = false;
    bool has_rest_ = false, repeated_ = false, plain_ = false;
    std::shared_ptr<const Restored> held_;
    std::vector<std::uint32_t> out_, small_;
    PlayerStats stats_;
};

}
