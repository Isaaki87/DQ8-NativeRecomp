// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launch/config.hpp"
#include "whack/whack.hpp"
#include "launch/dq8_pal.hpp"
#include "save/adventure_save.hpp"

#include <algorithm>
#include <charconv>

namespace alchemy::launch {
namespace {
template <typename T> bool number(const std::string &s, T &out) {
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && end == s.data() + s.size() && !s.empty();
}
}

const char *options_help() {
    return "  --elf F --iso F             ejecutable extraido y disco PAL (obligatorios)\n"
           "  --perfiles DIR              carpeta de perfiles (por defecto, partidas)\n"
           "  --perfil NOMBRE             perfil: tarjeta y estados propios (por defecto, principal)\n"
           "  --inicio original|titulo|nueva|cargar\n"
           "  --idioma en|fr|es|de|it     idioma de la consola, que es el que usa el juego (por defecto, en)\n"
           "  --aspecto 4:3|16:9          relacion de aspecto original del juego\n"
           "  --heroe NOMBRE              nombre para la partida nueva, de 1 a 8 letras del teclado del juego\n"
           "  --diario N                  diario de aventura, de 1 a 30\n"
           "  --reanudar RANURA           empieza desde un estado: 1 a 99, rapido o suspension\n"
           "  --suspender-al-salir        guarda la ranura suspension al terminar\n"
           "  --guardar-estado V:RANURA   guarda un estado en el VBlank V\n"
           "  --cargar-estado V:RANURA    carga un estado en el VBlank V\n"
           "  --sobrescribir-estados      permite sustituir ranuras numeradas\n"
           "  --reloj SEGUNDOS            reloj de consola fijo, para ejecuciones repetibles\n"
           "  --parar V                   termina en el VBlank V\n"
           "  --grabar-mando F            anota lo que pulsa el piloto\n"
           "  --repetir-mando F           repite unas pulsaciones anotadas sobre el arranque original\n"
           "  --cpu auto|interprete|nativo  como se ejecuta el codigo del EE (auto: nativo si esta compilado)\n"
           "  --simd auto|sse2|sse41|avx2   variante del codigo nativo; todas dan el mismo resultado\n"
           "  --vu1 auto|interprete|nativo  programas VU1 traducidos (auto: si estan compilados)\n"
           "  --grabar-vu1 DIR            deja ahi los programas VU1 sin traducir (contienen codigo del juego)\n"
           "  --huellas N:F               anota cada N VBlank la huella de cada parte de la maquina\n"
           "  --fotogramas N:DIR          vuelca la imagen cada N VBlank (contiene datos del juego: no publicar)\n"
           "  --tiempos F                 anota lo que tarda cada VBlank\n"
           "  --sin-traducir F            anota las direcciones ejecutadas sin codigo nativo\n"
           "  --whack CLAVE=VALOR         truco o valor de la partida, repetible: hp-infinito=si, oro=5000... (docs/WHACK.md); por defecto, ninguno\n"
           "  --whack canal               atiende ordenes en la carpeta whack del perfil mientras se juega\n"
           "  --ventana                   abre el juego en su ventana; implica --gs hardware (Alt+Intro o F11: pantalla completa)\n"
           "  --pantalla-completa         empieza sin bordes y a pantalla completa\n"
           "  --gs software|hardware      quien dibuja: referencia por software (por defecto) o AlchemyGS\n"
           "  --api auto|vulkan|d3d12|d3d11   API grafica (auto: la que elige IronCaps para esta tarjeta)\n"
           "  --adaptador NOMBRE          parte del nombre de la tarjeta grafica\n"
           "  --escala 1|1.25|1.5|1.75|2|3  resolucion interna; x3 es el maximo\n"
           "  --modo original|pc          original: la fluidez de PlayStation 2 (por defecto); pc: mas imagenes, el mismo ritmo de juego (experimental)\n"
           "  --fps 30|40|50|60           Modo PC: imagenes por segundo como mucho (por defecto, 60)\n"
           "  --depthhle si|no            Modo PC, experimental: las lecturas de profundidad del juego, en la CPU (por defecto, no)\n"
           "  --textos original|hd        letras del juego, o Kazing Text (por defecto con GPU): las mismas palabras a la resolucion de salida\n"
           "  --filtro lanczos|bilineal|fsr1  ZoomScaler, del tamano interno al de la ventana\n"
           "  --cinematicas original|720|1080|2160  las restauradas con alchemy_zing; donde falten, la original\n"
           "  --cinematicas-fps 25|60     cadencia original (por defecto) o la version a 60 generada antes\n"
           "  --cinematicas-fondo no|eco|equilibrado|turbo  seguir generandolas mientras se juega, solo con lo que sobre\n"
           "  --cinematicas-dir DIR       donde estan (por defecto, cinematicas)\n"
           "  --hilos 1|2|3               1: todo en uno; 2: emulacion y render; 3: ademas VU1 (por defecto)\n"
           "  --cache-shaders DIR         guarda los shaders compilados para arrancar antes\n"
           "  --preparar-shaders si|no    con --cache-shaders: antes de empezar, los de la API y la escala elegidas (por defecto, no)\n"
           "  --sin-sonido                no abre la tarjeta de sonido\n"
           "  --volumen 0..100            volumen general\n"
           "  --latencia-audio MS         cola de sonido, de 40 a 300 (por defecto, 60); mas alta aguanta mejor un equipo lento\n"
           "  --grabar-audio F.wav        guarda lo que genera la SPU2 (contiene musica del juego: no publicar)\n"
           "  --grabar-salida F.wav       guarda lo que se entrega a la tarjeta de sonido (idem)\n"
           "  --medir-audio F             anota cada segundo el estado de la cola y de la tarjeta de sonido\n"
           "  --sin-ritmo                 no espera al reloj de 50 campos; solo para medir\n"
           "  --parar-tras-menus          termina cuando los menus quedan resueltos\n";
}

std::vector<std::string> parse(const std::vector<std::string> &args, LaunchConfig &c) {
    std::vector<std::string> errors;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string &a = args[i];
        if (a == "--suspender-al-salir") { c.suspend_on_exit = true; continue; }
        if (a == "--parar-tras-menus") { c.stop_after_menus = true; continue; }
        if (a == "--sobrescribir-estados") { c.overwrite_states = true; continue; }
        if (a == "--ventana") { c.graphics.window = c.graphics.hardware = true; continue; }
        if (a == "--pantalla-completa") { c.graphics.fullscreen = true; continue; }
        if (a == "--sin-sonido") { c.audio.enabled = false; continue; }
        if (a == "--sin-ritmo") { c.no_pacing = true; continue; }
        static const char *const known[] = {"--volumen", "--latencia-audio", "--grabar-audio", "--grabar-salida", "--medir-audio", "--gs", "--api", "--adaptador", "--escala", "--modo", "--fps", "--depthhle", "--filtro", "--textos", "--hilos", "--cinematicas", "--cinematicas-fps", "--cinematicas-fondo", "--cinematicas-dir", "--cache-shaders", "--preparar-shaders", "--elf", "--iso", "--perfiles", "--perfil", "--inicio", "--idioma", "--aspecto", "--heroe", "--diario", "--reanudar", "--guardar-estado", "--cargar-estado", "--reloj", "--parar", "--grabar-mando", "--repetir-mando", "--cpu", "--vu1", "--grabar-vu1", "--simd", "--huellas", "--fotogramas", "--tiempos", "--cambiar-graficos", "--sin-traducir", "--whack"};
        if (std::find(std::begin(known), std::end(known), a) == std::end(known)) { errors.push_back("opcion desconocida: " + a); continue; }
        if (i + 1 >= args.size()) { errors.push_back("falta el valor de " + a); break; }
        const std::string &v = args[++i];
        const auto wrong = [&] { errors.push_back("valor no valido para " + a + ": " + v); };
        if (a == "--elf") c.elf = util::from_utf8(v);
        else if (a == "--iso") c.disc = util::from_utf8(v);
        else if (a == "--perfiles") c.profiles = util::from_utf8(v);
        else if (a == "--perfil") c.profile = v;
        else if (a == "--idioma") {
            static const char *const codes[] = {"en", "fr", "es", "de", "it"};
            const auto at = std::find(std::begin(codes), std::end(codes), v);
            if (at == std::end(codes)) wrong();
            else c.language = static_cast<int>(at - codes) + 1;
        }
        else if (a == "--inicio") {
            if (v == "original") c.start = Start::original;
            else if (v == "titulo") c.start = Start::title;
            else if (v == "nueva") c.start = Start::new_game;
            else if (v == "cargar") c.start = Start::load_game;
            else wrong();
        } else if (a == "--aspecto") {
            if (v == "4:3") c.aspect = Aspect::normal_4_3;
            else if (v == "16:9") c.aspect = Aspect::wide_16_9;
            else wrong();
        } else if (a == "--heroe") c.hero_name = v;
        else if (a == "--diario") { int n = 0; if (number(v, n)) c.log = n; else wrong(); }
        else if (a == "--reanudar") c.resume = v;
        else if (a == "--grabar-mando") c.pad_record = util::from_utf8(v);
        else if (a == "--repetir-mando") c.pad_replay = util::from_utf8(v);
        else if (a == "--volumen") { if (!number(v, c.audio.volume) || c.audio.volume < 0 || c.audio.volume > 100) wrong(); }
        else if (a == "--latencia-audio") { if (!number(v, c.audio.latency_ms) || c.audio.latency_ms < 40 || c.audio.latency_ms > 300) wrong(); }
        else if (a == "--grabar-audio") c.audio.record = util::from_utf8(v);
        else if (a == "--grabar-salida") c.audio.record_output = util::from_utf8(v);
        else if (a == "--medir-audio") c.audio.measures = util::from_utf8(v);
        else if (a == "--tiempos") c.timings = util::from_utf8(v);
        else if (a == "--sin-traducir") c.misses = util::from_utf8(v);
        else if (a == "--whack") {
            if (v == "canal") c.whack_channel = true;
            else try { (void)whack::parse_order(v), c.whack.push_back(v); } catch (const std::exception &e) { errors.push_back(e.what()); }
        } else if (a == "--grabar-vu1") c.vu1_record = util::from_utf8(v);
        else if (a == "--adaptador") c.graphics.adapter = v;
        else if (a == "--cache-shaders") c.graphics.shader_cache = util::from_utf8(v);
        else if (a == "--preparar-shaders") { if (v == "si" || v == "no") c.graphics.prepare_shaders = v == "si"; else wrong(); }
        else if (a == "--gs") {
            if (v == "software") c.graphics.hardware = false;
            else if (v == "hardware") c.graphics.hardware = true;
            else wrong();
        } else if (a == "--api") {
            if (v == "auto") c.graphics.api = GpuApi::automatic;
            else if (v == "vulkan") c.graphics.api = GpuApi::vulkan;
            else if (v == "d3d12") c.graphics.api = GpuApi::d3d12;
            else if (v == "d3d11") c.graphics.api = GpuApi::d3d11;
            else wrong();
        } else if (a == "--escala") {
            static const char *const steps[] = {"1", "1.25", "1.5", "1.75", "2", "3"};
            const auto it = std::find(std::begin(steps), std::end(steps), v);
            if (it == std::end(steps)) wrong();
            else c.graphics.scale_quarters = v == "3" ? 12 : 4 + static_cast<std::uint32_t>(it - std::begin(steps));
        } else if (a == "--modo") {
            if (v == "original") c.graphics.experience = Experience::original;
            else if (v == "pc") c.graphics.experience = Experience::pc;
            else wrong();
        } else if (a == "--fps") {
            unsigned n = 0;
            if (number(v, n) && (n == 30 || n == 40 || n == 50 || n == 60)) c.graphics.fps = n, c.graphics.fps_given = true;
            else wrong();
        } else if (a == "--depthhle") {
            if (v == "si" || v == "no") c.graphics.depth_hle = v == "si";
            else wrong();
        } else if (a == "--textos") {
            c.graphics.hd_text_given = true;
            if (v == "original") c.graphics.hd_text = false;
            else if (v == "hd") c.graphics.hd_text = true;
            else wrong();
        } else if (a == "--filtro") {
            if (v == "lanczos") c.graphics.filter = Filter::lanczos;
            else if (v == "bilineal") c.graphics.filter = Filter::bilinear;
            else if (v == "fsr1") c.graphics.filter = Filter::fsr1;
            else wrong();
        } else if (a == "--hilos") { if (!number(v, c.graphics.threads) || c.graphics.threads < 1 || c.graphics.threads > 3) wrong(); }
        else if (a == "--cinematicas") {
            int n = 0;
            if (v == "original") c.graphics.movies.height = 0;
            else if (number(v, n) && (n == 720 || n == 1080 || n == 2160)) c.graphics.movies.height = n;
            else wrong();
        } else if (a == "--cinematicas-fps") {
            if (v == "25" || v == "60") c.graphics.movies.fps = v == "25" ? 25 : 60;
            else wrong();
        } else if (a == "--cinematicas-fondo") {
            if (v != "no" && v != "eco" && v != "equilibrado" && v != "turbo") wrong();
            c.graphics.movies.background = v == "no" ? "" : v;
        } else if (a == "--cinematicas-dir") c.graphics.movies.folder = util::from_utf8(v);
        else if (a == "--cpu" || a == "--vu1") {
            Engine &e = a == "--cpu" ? c.engine : c.vu1;
            if (v == "auto") e = Engine::automatic;
            else if (v == "interprete") e = Engine::interpreter;
            else if (v == "nativo") e = Engine::native;
            else wrong();
        } else if (a == "--simd") {
            if (v == "auto") c.simd = Simd::automatic;
            else if (v == "sse2") c.simd = Simd::sse2;
            else if (v == "sse41") c.simd = Simd::sse41;
            else if (v == "avx2") c.simd = Simd::avx2;
            else wrong();
        } else if (a == "--fotogramas") {
            const auto colon = v.find(':');
            if (colon == std::string::npos || colon + 1 == v.size() || !number(v.substr(0, colon), c.frames_every) || !c.frames_every) wrong();
            else c.frames = util::from_utf8(v.substr(colon + 1));
        } else if (a == "--huellas") {
            const auto colon = v.find(':');
            if (colon == std::string::npos || colon + 1 == v.size() || !number(v.substr(0, colon), c.trace_every) || !c.trace_every) wrong();
            else c.trace = util::from_utf8(v.substr(colon + 1));
        } else if (a == "--reloj") { if (!number(v, c.console_clock) || c.console_clock < 0) wrong(); }
        else if (a == "--parar") { if (!number(v, c.stop_at) || !c.stop_at) wrong(); }
        else if (a == "--cambiar-graficos") {  // CAMPO:API:ESCALA:MODO, con los mismos valores que --api, --escala y --modo
            std::vector<std::string> part{""};
            for (const char ch : v)
                if (ch == ':') part.emplace_back();
                else part.back() += ch;
            GraphicsChange g;
            LaunchConfig one;
            if (part.size() != 4 || !number(part[0], g.vblank) || !g.vblank || !parse({"--api", part[1], "--escala", part[2], "--modo", part[3]}, one).empty()) { wrong(); continue; }
            g.api = one.graphics.api, g.scale_quarters = one.graphics.scale_quarters, g.experience = one.graphics.experience;
            c.graphics_changes.push_back(g);
        } else {
            StateOrder o{0, "", a == "--cargar-estado"};
            const auto colon = v.find(':');
            if (colon == std::string::npos || !number(v.substr(0, colon), o.vblank) || !o.vblank) { wrong(); continue; }
            o.slot = v.substr(colon + 1);
            c.states.push_back(std::move(o));
        }
    }
    return errors;
}

std::vector<std::string> validate(const LaunchConfig &c) {
    std::vector<std::string> e;
    if (c.elf.empty()) e.push_back("falta --elf");
    if (c.disc.empty()) e.push_back("falta --iso");
    const auto bad = [](unsigned char ch) { return ch < 0x20 || ch == 0x7F || std::string("\\/:*?\"<>|").find(static_cast<char>(ch)) != std::string::npos; };
    if (c.profile.empty() || c.profile.size() > 64 || c.profile.front() == '.' || c.profile.back() == '.' || c.profile.back() == ' ' || std::any_of(c.profile.begin(), c.profile.end(), bad)) e.push_back("el nombre del perfil no es valido");
    if (c.start == Start::new_game) {
        if (c.hero_name.empty()) e.push_back("una partida nueva necesita --heroe");
        else if (!dq8_pal::encode_name(c.hero_name, c.language)) e.push_back("el nombre del heroe debe tener de 1 a 8 letras de las que ofrece el juego");
    } else if (!c.hero_name.empty()) e.push_back("--heroe solo sirve con --inicio nueva: el nombre de una partida existente no se cambia");
    if (c.start == Start::load_game && !c.log) e.push_back("--inicio cargar necesita --diario");
    if (c.log && c.start != Start::load_game && c.start != Start::new_game) e.push_back("--diario solo sirve con --inicio nueva o cargar");
    if (c.log && (*c.log < 1 || *c.log > 30)) e.push_back("--diario va de 1 a 30");
    if (c.aspect && c.start == Start::original) e.push_back("--aspecto no se puede aplicar con --inicio original, que no toca el mando");
    if (c.resume && c.start != Start::original) e.push_back("--reanudar no se combina con --inicio: el estado ya tiene su partida");
    if (c.resume && !save::Slots::valid(*c.resume)) e.push_back("ranura no valida: " + *c.resume);
    if (!c.pad_replay.empty() && c.start != Start::original) e.push_back("--repetir-mando solo sirve con --inicio original: el piloto ya usa el mando");
    if (c.engine == Engine::interpreter && c.simd != Simd::automatic) e.push_back("--simd solo sirve con codigo nativo");
    if (!c.graphics_changes.empty() && (!c.graphics.hardware || c.graphics.threads < 2)) e.push_back("--cambiar-graficos necesita --gs hardware o --ventana, con al menos --hilos 2");
    if (c.graphics.window && !c.graphics.hardware) e.push_back("--ventana necesita --gs hardware");
    if (c.graphics.fullscreen && !c.graphics.window) e.push_back("--pantalla-completa necesita --ventana");
    if (c.graphics.experience == Experience::pc && !c.graphics.hardware) e.push_back("--modo pc necesita --gs hardware o --ventana");
    if (c.graphics.experience == Experience::pc && c.graphics.threads < 2) e.push_back("--modo pc necesita al menos --hilos 2");
    if (c.graphics.movies.height && !c.graphics.window) e.push_back("--cinematicas necesita --ventana");
    if (!c.graphics.movies.background.empty() && !c.graphics.movies.height) e.push_back("--cinematicas-fondo necesita --cinematicas 720, 1080 o 2160");
    if (c.graphics.movies.fps != 25 && !c.graphics.movies.height) e.push_back("--cinematicas-fps necesita --cinematicas 720, 1080 o 2160");
    if (c.graphics.prepare_shaders && (c.graphics.shader_cache.empty() || !c.graphics.hardware)) e.push_back("--preparar-shaders necesita --cache-shaders y --gs hardware o --ventana");
    if (c.graphics.depth_hle && c.graphics.experience != Experience::pc) e.push_back("--depthhle solo sirve con --modo pc");
    if (c.graphics.fps_given && c.graphics.experience != Experience::pc) e.push_back("--fps solo sirve con --modo pc");
    if (!c.graphics.hardware && (c.graphics.api != GpuApi::automatic || !c.graphics.adapter.empty() || c.graphics.scale_quarters != 4)) e.push_back("--api, --adaptador y --escala necesitan --gs hardware");
    if (c.graphics.hd_text_given && c.graphics.hd_text && !c.graphics.hardware) e.push_back("--textos hd necesita --gs hardware o --ventana");
    if ((!c.audio.record_output.empty() || !c.audio.measures.empty()) && (!c.graphics.window || c.no_pacing || !c.audio.enabled)) e.push_back("--grabar-salida y --medir-audio necesitan --ventana con sonido y a su ritmo");
    for (const auto &o : c.states)
        if (!save::Slots::valid(o.slot)) e.push_back("ranura no valida: " + o.slot);
    return e;
}

}
