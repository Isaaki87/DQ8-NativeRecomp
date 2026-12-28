// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Ventana nativa del juego y su entrada. No sabe nada del juego ni del GS: el lanzador podrá usar esta misma ventana antes de
// que arranque la sesión y después de que termine (docs/VENTANA.md).
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace alchemy::gfx {

struct PadState {
    std::uint16_t buttons = 0;                          // bits del mando de PS2
    std::uint8_t right_x = 128, right_y = 128, left_x = 128, left_y = 128;
};

// Lo que pasa en la ventana y no es del mando del juego. La interfaz lo recoge desde el hilo de la ventana.
struct Input {
    enum class Kind { key, character, move, click, wheel } kind;
    int code = 0;             // tecla virtual, letra UTF-16 o pasos de la rueda
    bool repeat = false;
    int x = 0, y = 0;         // ratón, en píxeles
};
enum class PadBrand { none, xbox, playstation, nintendo };

class Window {
public:
    Window() = default;
    ~Window();
    Window(const Window &) = delete;
    Window &operator=(const Window &) = delete;

    // Todo desde el mismo hilo, el que atiende los mensajes.
    bool open(const std::string &title, std::uint32_t width, std::uint32_t height, bool fullscreen, std::string &error);
    // Atiende los mensajes hasta que `finished` diga que sí. Cerrar la ventana solo avisa: la sesión termina de guardar primero.
    void pump(const std::function<bool()> &finished);
    void poll(unsigned wait_ms);          // una vuelta de mensajes, esperando a que haya alguno como mucho ese tiempo
    void toggle_fullscreen();             // sin bordes
    enum class Mode { windowed, borderless, fullscreen };
    // Pantalla completa cambia la resolución del monitor mientras dure; sin bordes usa la que haya. En ventana, tamaño de la imagen.
    bool set_mode(Mode mode, std::uint32_t width, std::uint32_t height);
    Mode mode() const { return mode_; }
    std::vector<Input> take_input();      // desde el hilo de la ventana
    void listen(bool on) { listening_ = on; }
    bool minimized() const;
    void set_title(const std::string &title);

    void *handle() const { return hwnd_; }
    // Desde cualquier hilo.
    std::uint32_t width() const { return static_cast<std::uint32_t>(size_.load() >> 32); }
    std::uint32_t height() const { return static_cast<std::uint32_t>(size_.load()); }
    bool close_requested() const { return close_.load(); }
    void request_close() { close_ = true; }
    void forget_close() { close_ = false; }  // la interfaz ha preguntado y el jugador se queda
    PadState pad(bool keyboard = true) const;  // teclado (solo con el foco) y primer mando XInput
    void vibrate(std::uint16_t motors) const;  // como lo pide el juego: byte bajo, motor pequeño; alto, grande
    static PadBrand connected_pad();           // por el fabricante del mando enchufado

    std::intptr_t message(unsigned message, std::uintptr_t w, std::intptr_t l);  // procedimiento de ventana

private:
    void *hwnd_ = nullptr;
    std::atomic<std::uint64_t> size_{0};
    std::atomic<bool> close_{false}, focused_{false};
    std::atomic<std::uint32_t> keys_{0};
    Mode mode_ = Mode::windowed;
    std::wstring changed_monitor_;  // el que tiene otra resolución por nosotros
    void restore_monitor();
    std::vector<Input> input_;
    bool listening_ = false;
    long style_ = 0;
    int left_ = 0, top_ = 0, right_ = 0, bottom_ = 0;
};

}
