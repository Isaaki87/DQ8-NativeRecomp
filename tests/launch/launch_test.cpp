// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Opciones y piloto contra un título simulado. El simulador imita lo observado en el juego (docs/LANZADOR_F2.md).
#include "launch/config.hpp"
#include "launch/dq8_camera.hpp"
#include "launch/menu_pilot.hpp"
#include "util/lock.hpp"

#include <chrono>
#include <cstdio>
#include <cstring>

using namespace alchemy::launch;

static int g_failures = 0;
static void check(bool ok, const char *what) {
    if (!ok) std::printf("FALLO: %s\n", what), ++g_failures;
}

// Título mínimo: reacciona a flancos del mando y mantiene las mismas variables que lee el piloto.
struct FakeTitle {
    std::vector<std::uint8_t> ram = std::vector<std::uint8_t>(32u << 20);
    static constexpr std::uint32_t kMain = 0x930000, kSlot = 0xA10000, kList = 0xA20000, kKeys = 0x1BD0000;
    bool has_saves, wrong_letter;
    std::uint16_t last = 0;
    int busy = 0, stage = 0, leaving = 0, x = 0, y = 0;
    std::string typed;
    int created = -1;

    FakeTitle(bool saves, bool wrong = false) : has_saves(saves), wrong_letter(wrong) {
        put(0x45EC80, 0x336F574D), put(0x45EC84, 6);
        put(0x3E1C5C, kMain), put(0x464390, kSlot), put(0x464394, kList), put(0x464408, kKeys);
        std::memcpy(ram.data() + 0x409B30, "Hero", 5);
        window(kMain, false, 3, 0), window(kSlot, false, 1, 0), window(kList, !saves, 2, 1);
        put(0x4643B0, 0xFFFF0000u | (saves ? 0 : 4));
    }
    void put(std::uint32_t a, std::uint32_t v) { std::memcpy(ram.data() + a, &v, 4); }
    std::uint32_t get(std::uint32_t a) const { std::uint32_t v; std::memcpy(&v, ram.data() + a, 4); return v; }
    void window(std::uint32_t w, bool open, int rows, int cursor) { put(w + 0x80, open ? 4 : 3), put(w + 0x110, static_cast<std::uint32_t>(rows)), put(w + 0x1F38, static_cast<std::uint32_t>(cursor)); }
    void screen(int s) { put(0x4643B0, 0xFFFF0000u | static_cast<std::uint32_t>(s)); }
    void keys() {
        const float fx = 14.0f + 25 * x, fy = 148.0f + 26 * y;
        std::memcpy(ram.data() + kKeys + 0x80, &fx, 4), std::memcpy(ram.data() + kKeys + 0x84, &fy, 4);
        put(kKeys + 0x10, 0x0008001F);
        for (std::size_t i = 0; i < typed.size(); ++i) ram[kKeys + 0x14 + 2 * i] = static_cast<std::uint8_t>(typed[i]);
        put(kKeys + 0x54, static_cast<std::uint32_t>(typed.size() << 16 | typed.size() * 2));
    }
    void step(std::uint16_t pad) {
        const std::uint16_t hit = pad & static_cast<std::uint16_t>(~last);
        last = pad;
        if (leaving && !--leaving) put(0x45EC84, 5);
        if (busy && --busy) return;
        const int s = static_cast<std::int16_t>(get(0x4643B0));
        const auto arrow = [&](std::uint32_t w, int low, int high) {
            const int c = static_cast<int>(get(w + 0x1F38));
            if (hit & kDown) put(w + 0x1F38, static_cast<std::uint32_t>(c == high ? low : c + 1));
            if (hit & kUp) put(w + 0x1F38, static_cast<std::uint32_t>(c == low ? high : c - 1));
        };
        if (s == 4) {
            if (get(kList + 0x110) == 2) {
                arrow(kList, 1, 2);
                if (hit & kCross) put(0x40EDE0, get(kList + 0x1F38) - 1), window(kList, true, 4, 1), busy = 10;
            } else if (hit & kCross) screen(0), busy = 100;
        } else if (s == 0) {
            if (get(kMain + 0x80) != 4) { if (hit & kStart && ++stage == 3) window(kMain, true, 3, 0), busy = 20; }
            else {
                arrow(kMain, 0, 2);
                if (hit & kCross) screen(get(kMain + 0x1F38) == 1 ? 1 : 2), window(kSlot, true, 1, 0), keys(), busy = 15;
            }
        } else if (s == 1) {
            if (hit & kLeft) x = x ? x - 1 : 15;
            if (hit & kRight) x = x == 15 ? 0 : x + 1;
            if (hit & kUp) y = y ? y - 1 : 7;
            if (hit & kDown) y = y == 7 ? 0 : y + 1;
            if (hit & kStart) x = 15, y = 1;
            if (hit & kCross) {
                if (x == 15 && y == 1) {
                    if (get(kKeys + 0x100)) screen(2);
                    put(kKeys + 0x100, 1), busy = 20;
                    std::memset(ram.data() + 0x409B30, 0, 9), std::memcpy(ram.data() + 0x409B30, typed.data(), typed.size());
                } else
                    for (int c = 1; c < 256; ++c)
                        if (const auto k = dq8_pal::key_for(static_cast<std::uint8_t>(c)); k && k->column == x && k->row == y) { typed += static_cast<char>(wrong_letter ? 'Z' : c); break; }
            }
            keys();
        } else if (s == 2) {
            if (get(kList + 0x110) != 5) {
                if (hit & kCross) window(kList, true, 5, 1), put(kSlot + 0x1F28, 0x01010001), busy = 180;
            } else if (created < 0) {
                int at = static_cast<int>(get(0x3E0984));
                if (hit & kRight) at = (at / 5 + 1) % 6 * 5 + at % 5;
                if (hit & kDown) at = at / 5 * 5 + (at + 1) % 5;
                if (hit & kUp) at = at / 5 * 5 + (at + 4) % 5;
                put(0x3E0984, static_cast<std::uint32_t>(at));
                if (hit & kCross) {
                    created = at, busy = 230;
                    if (typed.empty()) screen(0), leaving = 100;  // cargar: no marca nada y el título se descarga solo
                    else put(kList + 0x1F28, 0x01010801);
                }
            } else put(0x45EC84, 5);
        }
    }
};

struct Outcome { MenuPilot::Status status; std::string message; std::uint64_t at; int presses; };
static Outcome drive(FakeTitle &t, Goal goal, std::uint64_t most = 20000) {
    MenuPilot p(std::move(goal));
    std::uint64_t v = 1;
    int presses = 0;
    std::uint16_t last = 0;
    for (; v < most && p.status() == MenuPilot::Status::running; ++v) {
        const std::uint16_t pad = p.tick(dq8_pal::TitleView(t.ram), v);
        presses += pad && !last, last = pad;
        t.step(pad);
    }
    return {p.status(), p.message(), v, presses};
}

// Opciones gráficas y de VU1 (F4). La escala interna no puede pasar de x3 (D57) por ningún camino de la línea de órdenes.
// Memoria inventada con la petición de medir en su sitio: lo que se prueba es la previsión, sin nada del juego.
static bool sky(std::initializer_list<std::pair<int, int>> path, int asked = 1) {
    std::vector<std::uint8_t> ram(0x400000);
    const auto put = [&](std::uint32_t at, std::int32_t v) { std::memcpy(&ram[at], &v, 4); };
    put(0x3E0298, 0x100000), put(0x100270, 0x110000), put(0x110004, 512), put(0x110008, 448), put(0x103CC0, asked);
    dq8_pal::SkyRead read;
    bool last = false;
    for (const auto &[x, y] : path) put(0x103CC4, x), put(0x103CC8, y), last = read.coming(ram);
    return last;
}
static void sky_read() {
    check(sky({{-23, 65}, {-11, 65}, {1, 66}}), "el sol va a entrar en pantalla: se avisa");
    check(!sky({{-60, 65}, {-48, 65}, {-36, 65}}), "aun lejos del borde: no");
    check(!sky({{8, 65}, {0, 65}, {-8, 65}}), "saliendo: no");
    check(!sky({{1, 65}, {1, 65}}), "quieto en el borde: no");
    check(!sky({{-400, 65}, {200, 65}}), "un salto es otro plano: no");
    check(!sky({{1, 66}}), "con un solo dato no se preve");
    check(!sky({{-23, 65}, {-11, 65}, {1, 66}}, 0), "sin peticion: no");
    dq8_pal::SkyRead none;
    check(!none.coming({}) && !none.coming(std::vector<std::uint8_t>(64)), "sin memoria no se lee fuera");
}

static void graphics_options() {
    const auto read = [](std::vector<std::string> extra, LaunchConfig &c) {
        std::vector<std::string> args{"--elf", "a", "--iso", "b"};
        args.insert(args.end(), extra.begin(), extra.end());
        auto e = parse(args, c);
        if (e.empty()) e = validate(c);
        return e.empty();
    };
    LaunchConfig d;
    check(read({}, d) && !d.graphics.hardware && !d.graphics.window && d.graphics.scale_quarters == 4 && d.graphics.filter == Filter::lanczos, "graficos por defecto");
    LaunchConfig w;
    check(read({"--ventana", "--api", "d3d12", "--escala", "1.75", "--filtro", "bilineal", "--hilos", "2", "--pantalla-completa"}, w) && w.graphics.hardware && w.graphics.window &&
              w.graphics.api == GpuApi::d3d12 && w.graphics.scale_quarters == 7 && w.graphics.filter == Filter::bilinear && w.graphics.threads == 2 && w.graphics.fullscreen, "opciones de ventana");
    LaunchConfig x;
    check(read({"--gs", "hardware", "--escala", "2"}, x) && x.graphics.scale_quarters == 8, "escala x2");
    LaunchConfig x3;
    check(read({"--gs", "hardware", "--escala", "3"}, x3) && x3.graphics.scale_quarters == 12, "escala x3");
    for (const char *bad : {"0", "0.5", "1.1", "2.25", "2.5", "4", "-1", ""}) { LaunchConfig c; check(!read({"--gs", "hardware", "--escala", bad}, c), "escala fuera de rango rechazada"); }
    for (const char *bad : {"0", "4", "x"}) { LaunchConfig c; check(!read({"--gs", "hardware", "--hilos", bad}, c), "hilos fuera de rango rechazados"); }
    { LaunchConfig c; check(!read({"--api", "vulkan"}, c), "API sin GPU rechazada"); }
    { LaunchConfig c; check(!read({"--gs", "hardware", "--api", "opengl"}, c), "API desconocida rechazada"); }
    { LaunchConfig c; check(!read({"--pantalla-completa"}, c), "pantalla completa sin ventana rechazada"); }
    { LaunchConfig c; check(!read({"--ventana", "--gs", "software"}, c), "ventana por software rechazada"); }
    // Kazing Text (F9): encendido con GPU mientras no se pida lo contrario. Sin GPU no molesta, y pedirlo es un error.
    { LaunchConfig c; check(read({"--gs", "hardware"}, c) && c.graphics.hd_text, "Kazing Text por defecto con GPU"); }
    { LaunchConfig c; check(read({"--gs", "hardware", "--textos", "hd"}, c) && c.graphics.hd_text, "Kazing Text activado"); }
    { LaunchConfig c; check(read({"--gs", "hardware", "--textos", "original"}, c) && !c.graphics.hd_text, "Kazing Text desactivado"); }
    { LaunchConfig c; check(!read({"--gs", "hardware", "--textos", "si"}, c), "valor de --textos desconocido rechazado"); }
    { LaunchConfig c; check(!read({"--textos", "hd"}, c), "Kazing Text sin GPU rechazado"); }
    // Modo original y Modo PC (F7.1). El original es el de siempre mientras no se pida otra cosa.
    { LaunchConfig c; check(read({"--ventana"}, c) && c.graphics.experience == Experience::original, "el Modo original es el de por defecto"); }
    { LaunchConfig c; check(read({"--ventana", "--modo", "pc"}, c) && c.graphics.experience == Experience::pc && c.graphics.fps == 60, "Modo PC, 60 por defecto"); }
    for (const unsigned n : {30u, 40u, 50u, 60u}) { LaunchConfig c; check(read({"--ventana", "--modo", "pc", "--fps", std::to_string(n)}, c) && c.graphics.fps == n, "limite de imagenes"); }
    for (const char *bad : {"0", "25", "29", "61", "120", "-60", "x", ""}) { LaunchConfig c; check(!read({"--ventana", "--modo", "pc", "--fps", bad}, c), "limite fuera de lista rechazado"); }
    { LaunchConfig c; check(!read({"--ventana", "--fps", "60"}, c), "limite sin Modo PC rechazado"); }
    { LaunchConfig c; check(read({"--ventana", "--modo", "pc"}, c) && !c.graphics.depth_hle, "DepthHLE, apagado si no se pide"); }
    { LaunchConfig c; check(read({"--ventana", "--modo", "pc", "--depthhle", "si"}, c) && c.graphics.depth_hle, "DepthHLE a peticion"); }
    { LaunchConfig c; check(read({"--ventana", "--cache-shaders", "x", "--preparar-shaders", "si"}, c) && c.graphics.prepare_shaders, "preparar los shaders antes de empezar"); }
    { LaunchConfig c; check(!read({"--ventana", "--preparar-shaders", "si"}, c) && !read({"--ventana", "--cache-shaders", "x", "--preparar-shaders", "x"}, c), "prepararlos sin cache o con otro valor, rechazado"); }
    { LaunchConfig c; check(!read({"--ventana", "--depthhle", "si"}, c) && !read({"--ventana", "--modo", "pc", "--depthhle", "x"}, c), "DepthHLE sin Modo PC o con otro valor, rechazado"); }
    { LaunchConfig c; check(!read({"--modo", "pc"}, c), "Modo PC por software rechazado"); }
    { LaunchConfig c; check(!read({"--ventana", "--modo", "pc", "--hilos", "1"}, c), "Modo PC con un hilo rechazado"); }
    { LaunchConfig c; check(!read({"--ventana", "--modo", "turbo"}, c), "modo desconocido rechazado"); }
    { LaunchConfig c; check(read({"--ventana"}, c) && c.graphics.movies.height == 0 && c.graphics.movies.background.empty(), "cinematicas originales por defecto y nada de fondo"); }
    for (const int n : {720, 1080, 2160}) { LaunchConfig c; check(read({"--ventana", "--cinematicas", std::to_string(n), "--cinematicas-fps", "60"}, c) && c.graphics.movies.height == n && c.graphics.movies.fps == 60, "cinematicas restauradas"); }
    for (const char *bad : {"480", "4320", "-1", "x", ""}) { LaunchConfig c; check(!read({"--ventana", "--cinematicas", bad}, c), "altura de cinematicas fuera de lista rechazada"); }
    { LaunchConfig c; check(!read({"--cinematicas", "1080"}, c), "cinematicas restauradas sin ventana rechazadas"); }
    { LaunchConfig c; check(!read({"--ventana", "--cinematicas-fps", "60"}, c) && !read({"--ventana", "--cinematicas", "1080", "--cinematicas-fps", "50"}, c), "cadencia de cinematicas no valida rechazada"); }
    { LaunchConfig c; check(read({"--ventana", "--cinematicas", "720", "--cinematicas-fondo", "eco"}, c) && c.graphics.movies.background == "eco", "generacion de fondo"); }
    { LaunchConfig c; check(!read({"--ventana", "--cinematicas-fondo", "eco"}, c) && !read({"--ventana", "--cinematicas", "720", "--cinematicas-fondo", "maximo"}, c), "generacion de fondo no valida rechazada"); }
    { LaunchConfig c; check(read({"--vu1", "interprete"}, c) && c.vu1 == Engine::interpreter && c.engine == Engine::automatic, "VU1 aparte del EE"); }
    { LaunchConfig c; check(!read({"--vu1", "jit"}, c), "VU1 desconocido rechazado"); }
}

// La cámara: solo se toca lo que es una cámara del juego, y solo si hace falta.
void camera() {
    using namespace dq8_pal;
    std::vector<std::uint8_t> ram(32u << 20);
    const auto put = [&](std::uint32_t at, std::uint32_t v) { std::memcpy(ram.data() + at, &v, 4); };
    const auto get = [&](std::uint32_t at) { std::uint32_t v; std::memcpy(&v, ram.data() + at, 4); return v; };
    constexpr std::uint32_t turn = 0x3D99999A, tilt = 0x40400000, minus = 0x80000000;
    const auto object = [&](std::uint32_t slot, std::uint32_t p, std::uint32_t type, std::uint32_t speed) {
        put(0x3FEB2C + slot * 0x3C, p);
        if (p + 0x24C < ram.size()) put(p + 0xC0, type), put(p + 0x244, speed), put(p + 0x248, tilt), put(p + 0x24C, speed);
    };
    CameraControl c(ram);
    check(c.orient({true, true}) == 0, "sin camaras no se toca nada");
    put(0x3FEB28, 6);
    object(0, 0x93C250, 0x3DDBB0, turn), object(1, 0x93CE30, 0x3DEAF0, turn), object(2, 0x940000, 0x3DDB20, turn), object(3, 0x950000, 0x3DDBB0, 0x41200000), object(4, 0x1FFFFF0, 0, 0);
    const auto original = ram;
    check(c.orient({}) == 2 && c.option() == CameraInversion{} && ram == original, "sin invertir no se escribe ni un byte");
    check(c.orient({true, false}) == 2 && get(0x93C250 + 0x244) == (turn | minus) && get(0x93C250 + 0x24C) == (turn | minus) && get(0x93C250 + 0x248) == tilt && get(0x93CE30 + 0x244) == (turn | minus), "solo la horizontal");
    check(get(0x940000 + 0x244) == turn && get(0x950000 + 0x244) == 0x41200000, "lo que no es una camara se deja");
    check(c.orient({false, true}) == 2 && get(0x93C250 + 0x244) == turn && get(0x93C250 + 0x248) == (tilt | minus), "solo la vertical, y repetir no la vuelve a girar");
    check(c.orient({false, true}) == 2 && c.orient({}) == 2 && ram == original, "al quitarla todo queda como estaba");

    CameraChoice who;
    constexpr int h = CameraChoice::kHorizontal, v = CameraChoice::kVertical, none = CameraChoice::kUnset;
    check(who.tick(c, none) == none && ram == original, "sin elegir nada, el juego original");
    c.option({false, true});
    check(who.tick(c, none) == v && get(0x93C250 + 0x248) == (tilt | minus), "sin elegir, vale lo que ya tenia el jugador en su partida");
    check(who.tick(c, h) == h && c.option() == CameraInversion{true, false}, "lo elegido en el lanzador se aplica en el acto");
    c.option({true, true});
    check(who.tick(c, h) == (h | v), "lo cambiado en el menu del juego llega al lanzador");
    check(who.tick(c, h | v) == (h | v) && who.tick(c, 0) == 0 && ram == original, "y se puede quitar");
    who.forget(), c.option({true, true});
    check(who.tick(c, 0) == 0 && c.option() == CameraInversion{}, "otra partida no cambia lo elegido");
}

int main(int argc, char **argv) {
    graphics_options();
    sky_read();
    camera();
    const bool negative = argc > 1 && !std::strcmp(argv[1], "--inyectar");
    using S = MenuPilot::Status;
    {
        LaunchConfig c;
        const auto e = parse({"--elf", "a", "--iso", "b", "--perfil", "Ana", "--inicio", "nueva", "--aspecto", "16:9", "--heroe", "Jos\xC3\xA9", "--diario", "7", "--guardar-estado", "900:rapido", "--parar", "1000", "--reloj", "5", "--suspender-al-salir"}, c);
        check(e.empty() && validate(c).empty(), "opciones correctas");
        check(c.start == Start::new_game && c.aspect == Aspect::wide_16_9 && c.log == 7 && c.states.size() == 1 && c.states[0].slot == "rapido" && !c.states[0].load && c.stop_at == 1000 && c.console_clock == 5 && c.suspend_on_exit, "opciones leidas");
        const auto wrong = [](std::vector<std::string> a) { LaunchConfig x; a.insert(a.begin(), {"--elf", "a", "--iso", "b"}); auto r = parse(a, x); if (r.empty()) r = validate(x); return !r.empty(); };
        LaunchConfig m;
        check(parse({"--cpu", "nativo", "--simd", "sse41", "--huellas", "25:C:/x/h.txt"}, m).empty() && m.engine == Engine::native && m.simd == Simd::sse41 && m.trace_every == 25 && m.trace == "C:/x/h.txt", "motor, variante y huellas");
        check(wrong({"--cpu", "jit"}) && wrong({"--simd", "avx9"}) && wrong({"--huellas", "0:f"}) && wrong({"--huellas", "10:"}) && wrong({"--cpu", "interprete", "--simd", "avx2"}), "rechaza motores y huellas mal escritos");
        check(!wrong({}), "por defecto, arranque original");
        for (const auto &a : std::vector<std::vector<std::string>>{{"--aspecto", "4:3"}, {"--aspecto", "21:9", "--inicio", "titulo"}, {"--inicio", "nueva"}, {"--inicio", "nueva", "--heroe", "Demasiado"}, {"--inicio", "nueva", "--heroe", " A"},
                 {"--inicio", "cargar"}, {"--inicio", "cargar", "--diario", "31"}, {"--inicio", "cargar", "--diario", "1", "--heroe", "A"}, {"--perfil", "../x"}, {"--perfil", ""}, {"--reanudar", "0"}, {"--inicio", "titulo", "--reanudar", "1"},
                 {"--diario", "3"}, {"--guardar-estado", "x:1"}, {"--cargar-estado", "5:zz"}, {"--parar"}, {"--otra"}, {"--diario", "3x"}})
            check(wrong(a), a.empty() ? "" : (a[0] + " incorrecto").c_str());
    }
    check(dq8_pal::encode_name("\xC3\x91u-?!\xC3\x9F") == std::string("\xD1u-?!\xDF") && !dq8_pal::encode_name("\xE2\x82\xAC") && !dq8_pal::encode_name("") && !dq8_pal::encode_name("\xC3"), "codificacion del nombre");
    check(dq8_pal::key_for(0xD1, 3)->column == 12 && dq8_pal::key_for(0xD1, 1)->column == 13 && !dq8_pal::encode_name("\xC3\x87", 3) && dq8_pal::encode_name("\xC3\x95", 2) && !dq8_pal::encode_name("\xC3\x95", 4), "teclado segun el idioma");

    {
        FakeTitle t(false);
        const auto before = t.ram;
        const auto r = drive(t, {Start::original, {}, {}, 0}, 300);
        check(r.presses == 0 && t.ram == before, "el arranque original no se toca");
    }
    for (const bool wide : {false, true}) {
        FakeTitle t(false);
        const auto r = drive(t, {Start::title, wide ? Aspect::wide_16_9 : Aspect::normal_4_3, {}, 0});
        check(r.status == S::done && t.get(0x40EDE0) == (wide ? 1u : 0u), "ajustes iniciales con el aspecto pedido");
    }
    for (const int log : {0, 4, 5, 29}) {
        FakeTitle t(false);
        const auto r = drive(t, {Start::new_game, Aspect::wide_16_9, *dq8_pal::encode_name("N\xC3\xB3-\xC3\x9Cz\xC3\x9F!o"), log});
        check(r.status == S::done && t.typed == "N\xF3-\xDCz\xDF!o" && t.created == log, "partida nueva completa");
    }
    {
        FakeTitle t(true);
        const auto r = drive(t, {Start::load_game, {}, {}, negative ? 13 : 12});
        check(r.status == S::done && t.created == 12, "carga del diario pedido");
    }
    {
        FakeTitle t(true);  // la partida existente impone 4:3
        const auto r = drive(t, {Start::new_game, Aspect::wide_16_9, "A", 3});
        check(r.status == S::failed && t.created < 0, "aspecto impuesto por la partida: se detiene sin crear nada");
    }
    {
        FakeTitle t(false, true);
        const auto r = drive(t, {Start::new_game, {}, "AB", 0});
        check(r.status == S::failed && t.created < 0, "letra equivocada: se detiene sin guardar");
    }
    {
        // El diario ya señalado: la primera pulsación llega mientras el juego lee la tarjeta y se pierde.
        FakeTitle t(true);
        const auto r = drive(t, {Start::load_game, {}, {}, 0});
        check(r.status == S::done && t.created == 0, "carga el primer diario aunque el juego ignore la primera pulsacion");
    }
    {
        FakeTitle t(true);
        t.busy = 1 << 30;
        const auto r = drive(t, {Start::title, {}, {}, 0});
        check(r.status == S::failed && r.at < 3000, "un juego parado no lo deja pulsando para siempre");
    }
    {
        const auto dir = std::filesystem::temp_directory_path() / ("alchemy_cerrojo_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));  // ctest corre a la vez la prueba y su control
        bool second = false;
        {
            const alchemy::util::ProfileLock one(dir);
            try { const alchemy::util::ProfileLock two(dir); second = true; } catch (const std::exception &) {}
        }
        check(!second, "un perfil no se abre dos veces");
        try { const alchemy::util::ProfileLock again(dir); } catch (const std::exception &) { check(false, "el cerrojo se libera"); }
        std::error_code gone;
        std::filesystem::remove_all(dir, gone);
    }
    std::printf("%s\n", g_failures ? "con fallos" : "ok");
    return g_failures ? 1 : 0;
}
