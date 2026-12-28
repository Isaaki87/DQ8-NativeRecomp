// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Dibujo de la interfaz: rectángulos, letras, formas e imágenes en una capa transparente encima de la ventana. Con DirectComposition la capa
// queda sobre lo que presente el juego, con la API que sea, y se retira entera mientras se juega.
#pragma once
#include "text/outline_font.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace alchemy::launcher {

struct Color { float r = 1, g = 1, b = 1, a = 1; Color with(float alpha) const { return {r, g, b, a * alpha}; } };
Color mix(Color a, Color b, float t);

enum class Align { left, center, right };
// Dibujos propios, en contornos: se rellenan al tamaño que haga falta, como las letras.
enum class Shape { dagger_blade, dagger_grip, corner, flourish, glow, disc, ring, cross, circle, square, triangle, arrow_left, arrow_right, arrow_up, arrow_down, check, count };

struct Picture { int id = -1, width = 0, height = 0; explicit operator bool() const { return id >= 0; } };

class Canvas {
public:
    Canvas();
    ~Canvas();
    Canvas(const Canvas &) = delete;
    Canvas &operator=(const Canvas &) = delete;

    // Con ventana, la capa se pone sobre ella. Sin ella, dibuja en memoria: para las pruebas.
    bool open(void *window, const std::filesystem::path &font, std::string &error);
    void show(bool on);    // quita o pone la capa; oculta no consume nada

    // Una imagen: las coordenadas son píxeles. `end` presenta y, con ventana, espera a la pantalla.
    bool begin(int width, int height, Color clear);
    void end(bool wait = true);
    void opacity(float alpha) { opacity_ = alpha; }  // de todo lo que se dibuje después
    void clip(float x, float y, float w, float h);   // y sin argumentos útiles (w <= 0), todo

    void fill(float x, float y, float w, float h, Color c) { gradient(x, y, w, h, c, c); }
    void gradient(float x, float y, float w, float h, Color top, Color bottom);
    void across(float x, float y, float w, float h, Color left, Color right);
    float text(float x, float baseline, float size, Color c, std::string_view utf8, Align align = Align::left);  // devuelve la anchura
    float measure(float size, std::string_view utf8);
    void shape(Shape s, float x, float y, float w, float h, Color c, bool mirror_x = false, bool mirror_y = false);
    void picture(const Picture &p, float x, float y, float w, float h, float alpha = 1);

    Picture load(const std::filesystem::path &file);                             // PNG, JPEG y lo que lea Windows; vacía si no se puede
    Picture make(const std::uint32_t *rgba, int width, int height);              // sin premultiplicar
    void drop(Picture &p);
    // Fondo que se repite a lo ancho sin que se note la unión: prepara una vez la textura continua al tamaño de la pantalla.
    bool backdrop(const std::filesystem::path &file, float zoom, float center);  // falso: no hay imagen
    void backdrop_made(const std::uint32_t *rgba, int width, int height, float zoom);
    void draw_backdrop(double turns);                                            // vueltas dadas, de derecha a izquierda

    bool capture(const std::filesystem::path &png);  // lo último que se ha dibujado
    const std::string &device() const;
    static bool encode(const std::filesystem::path &file, const std::uint32_t *rgba, int width, int height, int out_width, int out_height);  // .png o .jpg

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    float opacity_ = 1;
};

}
