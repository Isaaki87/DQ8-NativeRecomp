// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Páginas del lanzador: qué opciones hay, cómo se recorren y cómo se pintan. No sabe qué hacen.
#pragma once
#include "gfx/window.hpp"
#include "launcher/canvas.hpp"
#include "launcher/theme.hpp"

#include <functional>
#include <string>
#include <vector>

namespace alchemy::launcher {

enum class Nav { up, down, left, right, accept, back, extra, erase, previous, next, start };
enum class Icons { keyboard, xbox, playstation, nintendo };

struct Item {
    std::string label, value;
    std::string help;               // debajo del panel, cuando está señalada
    std::string why;                // no vacío: no se puede usar, y este es el motivo
    std::function<void()> go;
    std::function<void(int)> change;  // -1 o +1
    std::string detail, note;       // segunda línea, y un aviso a la derecha: solo en filas altas
    Picture picture;
    bool danger = false;
    int check = -1;                 // casilla delante del texto: 0 vacía, 1 marcada
    Item() = default;
    Item(std::string l, std::string h = {}) : label(std::move(l)), help(std::move(h)) {}
};

struct Keyboard {
    std::vector<std::vector<std::string>> rows;  // una tecla por letra
    std::string text;
    int most = 8, x = 0, y = 0;
};

struct Progress { double part = -1; std::string label, detail; };  // part < 0: en marcha, sin saber cuánto falta

struct Page {
    enum class Look { menu, list, saves, dialog, keyboard, reading } look = Look::list;
    std::string title;
    std::vector<Item> items;
    std::vector<std::string> body;            // párrafos: diálogos y lectura
    std::function<void(Page &)> fill;         // rehace las opciones; tras cada acción
    std::function<void()> back;               // vacío: se cierra la página
    std::function<bool(Nav)> on_nav;          // primero que nadie; verdadero: ya está atendido
    std::function<bool(Progress &)> progress; // barra de avance
    std::function<void(const std::string &)> done;  // teclado: nombre aceptado
    Keyboard keyboard;
    int cursor = 0;
    float width = 1240;

    // Del dibujo.
    float scroll = 0, cursor_y = -1;
    std::uint64_t opened = 0;
    std::vector<std::string> lines;           // el cuerpo, ya partido
    float lines_for = 0;
    struct Hit { float x0, y0, x1, y1; int item; int side; };
    std::vector<Hit> hits;
};

class Ui {
public:
    Ui(Canvas &canvas, const Theme &theme) : canvas_(canvas), theme_(theme) {}
    void size(int width, int height);
    float unit() const { return u_; }
    void draw(Page &page, double now, Icons icons, bool top);  // top: es la que recibe el mando
    void picture_logo(const Picture &logo, double alpha, float center_y = -1);  // -1: su sitio en el menú
    void footer(const std::string &version);
    void notice(const std::string &text, double alpha);       // aviso arriba, sin parar nada
    void fps(const std::string &text);
    void panel(float x, float y, float w, float h);           // en unidades
    void bar(const Progress &g, float x, float y, float w, double now);
    void hint(float &x, float y, Icons icons, Nav nav, const std::string &text);  // de derecha a izquierda
    float text(float x, float y, float size, Color c, std::string_view s, Align a = Align::left, bool shadow = true);
    std::vector<std::string> wrap(std::string_view s, float size, float width);
    float columns() const { return w_ / u_; }
    float rows() const { return h_ / u_; }

private:
    void list(Page &p, double now, float x, float y, float w, float h, bool top);
    void grid(Page &p, double now, float x, float y, float w, bool top);
    void dagger(float x, float y, double now);
    void help(Page &p, float x, float y, float w);
    Canvas &canvas_;
    const Theme &theme_;
    float w_ = 0, h_ = 0, u_ = 1;
    std::string help_text_;
    std::vector<std::string> help_lines_;
    float help_width_ = 0;
};

}
