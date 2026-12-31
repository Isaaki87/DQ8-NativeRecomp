// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Lo que el anfitrión puede pedir al arrancar. La comparten la CLI, el futuro Adventure Launcher y SageTest.
#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace alchemy::launch {

enum class Start {
    original,  // nadie toca el mando: el arranque de la consola, referencia para pruebas diferenciales
    title,     // resuelve los ajustes iniciales y se detiene en el menú del título
    new_game,  // crea una partida con el nombre pedido
    load_game  // carga un diario existente
};
enum class Engine { automatic, interpreter, native };  // automático: nativo si esta compilación lo lleva
enum class Simd { automatic, sse2, sse41, avx2 };
enum class Aspect { normal_4_3, wide_16_9 };

enum class GpuApi { automatic, vulkan, d3d12, d3d11 };
enum class Experience { original, pc };        // la fluidez de la consola, o más imágenes con el mismo ritmo de juego
enum class Filter { bilinear, lanczos, fsr1 };  // ZoomScaler: del tamaño interno al de la ventana

struct Movies {  // ZING: cinemáticas restauradas de antemano (docs/ZING.md)
    int height = 0;           // 0: las originales; 720, 1080 o 2160
    int fps = 25;             // 25, la cadencia original, o 60
    std::filesystem::path folder = "cinematicas";
    bool on_battery = false;  // seguir de fondo sin enchufe
    std::string background;   // perfil con el que seguir generando mientras se juega: eco, equilibrado o turbo; vacío, no
};

struct Graphics {
    bool hardware = false;    // false: rasterizador de software del runtime, sin ventana
    bool window = false, fullscreen = false;
    bool wide = false;        // relación de aspecto con la que se muestra: 16:9 o 4:3
    GpuApi api = GpuApi::automatic;
    std::string adapter;      // parte del nombre de la tarjeta; vacío: la elige IronCaps
    std::uint32_t scale_quarters = 4;  // resolución interna en cuartos: 4 es x1, 8 es x2 y 12 es x3, el máximo (D57)
    Filter filter = Filter::lanczos;
    Experience experience = Experience::original;
    unsigned fps = 60;        // Modo PC: imágenes por segundo como mucho; 30, 40, 50 o 60
    bool fps_given = false;
    bool depth_hle = false;   // Modo PC, experimental: contesta en la CPU las lecturas de profundidad del juego (docs/DEPTHHLE.md)
    unsigned threads = 3;     // 1: todo en uno; 2: emulación y render; 3: además VU1
    std::filesystem::path shader_cache;
    bool prepare_shaders = false;  // con la caché: antes de empezar, los de la API y la escala elegidas
    bool vsync = true;        // sin él, cada imagen sale en cuanto está, aunque se vea cortada
    bool hd_text = true;      // Kazing Text: las letras, con una fuente libre y a la resolución de salida (docs/KAZING_TEXT.md); solo con GPU
    bool hd_text_given = false;
    Movies movies;
    std::uint64_t frames_every = 0;
    std::filesystem::path frames;
};

struct Audio {
    bool enabled = true;           // con ventana y a su ritmo; sin ellos no hay reloj con el que sonar
    int volume = 100;              // de 0 a 100
    unsigned latency_ms = 60;      // cola que se intenta mantener entre el juego y la tarjeta
    std::filesystem::path record;  // lo que genera la SPU2, muestra a muestra
    std::filesystem::path record_output;  // lo que se entrega a la tarjeta
    std::filesystem::path measures;       // una línea por segundo
};

struct StateOrder {
    std::uint64_t vblank = 0;
    std::string slot;
    bool load = false;
};

struct GraphicsChange {  // diagnóstico: lo que hace el lanzador en la pausa, en un campo exacto
    std::uint64_t vblank = 0;
    GpuApi api = GpuApi::automatic;
    std::uint32_t scale_quarters = 4;
    Experience experience = Experience::original;
};

struct LaunchConfig {
    std::filesystem::path elf, disc;
    std::filesystem::path profiles = "partidas";
    std::string profile = "principal";
    Start start = Start::original;
    std::optional<Aspect> aspect;  // con partidas en la tarjeta, el juego usa el de la partida y este se comprueba
    int language = 0;              // idioma de la consola (1 inglés, 2 francés, 3 español, 4 alemán, 5 italiano); 0, el del runtime
    std::string hero_name;         // UTF-8
    std::optional<int> log;        // diario 1 a 30; en partida nueva, por defecto el primero libre
    std::optional<std::string> resume;  // ranura de Adventure Save con la que empezar
    bool suspend_on_exit = false;
    bool overwrite_states = false;
    std::vector<StateOrder> states;
    std::vector<GraphicsChange> graphics_changes;
    std::int64_t console_clock = -1;  // -1: el reloj del equipo
    std::uint64_t stop_at = 0;        // VBlank en el que parar; 0: no parar
    std::filesystem::path pad_record, pad_replay;  // «VBLANK MÁSCARA» por línea, un renglón por cambio
    Engine engine = Engine::automatic;
    Simd simd = Simd::automatic;
    Engine vu1 = Engine::automatic;    // programas VU1 traducidos; los desconocidos van siempre al intérprete
    std::filesystem::path vu1_record;  // carpeta donde dejar los programas VU1 que falten por traducir
    std::uint64_t trace_every = 0;     // cada cuántos VBlank se anota la huella de cada parte de la máquina
    std::filesystem::path trace;       // destino de esas huellas
    std::uint64_t frames_every = 0;    // cada cuántos VBlank se vuelca la imagen
    std::filesystem::path frames;
    std::filesystem::path timings;     // una línea por VBlank con lo que ha tardado
    std::filesystem::path misses;      // direcciones ejecutadas sin código nativo
    std::vector<std::string> whack;    // órdenes «clave=valor» de WHACK; vacío: apagado (docs/WHACK.md)
    bool whack_channel = false;        // atiende además las que lleguen al perfil mientras se juega
    Graphics graphics;
    Audio audio;
    bool no_pacing = false;           // con ventana, corre sin esperar al reloj de 50 campos; para medir
    bool stop_after_menus = false;    // termina cuando el piloto acaba; para pruebas

    std::filesystem::path profile_dir() const { return profiles / std::filesystem::path(std::u8string(profile.begin(), profile.end())); }
    std::filesystem::path card() const { return profile_dir() / "tarjeta.ps2"; }
};

// Consume los argumentos conocidos y devuelve los errores en claro; vacío si todo está bien.
std::vector<std::string> parse(const std::vector<std::string> &args, LaunchConfig &config);
// Coherencia entre opciones, sin tocar el disco.
std::vector<std::string> validate(const LaunchConfig &config);
const char *options_help();

}
