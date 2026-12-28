// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// ZING: prepara las cinemáticas restauradas a partir del disco del usuario. Uso: docs/ZING.md.
#include "zing/clip.hpp"
#include "zing/generator.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstdio>
#include <string>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

using namespace alchemy;
namespace {
std::atomic<bool> cancel{false};

const char *const kHelp =
    "alchemy_zing ORDEN [opciones]\n"
    "  estado      que hay hecho, cuanto falta y cuanto ocuparia\n"
    "  generar     crea lo que falte; Ctrl+C lo corta y la proxima vez sigue por ahi\n"
    "  verificar   comprueba las huellas; con --reparar, lo danado se volvera a generar\n"
    "  exportar F  guarda lo hecho en un paquete personal, para otro equipo tuyo\n"
    "  importar F  anade lo que falte de un paquete hecho con el mismo disco\n"
    "  gpus        tarjetas que puede usar\n"
    "Opciones:\n"
    "  --iso F                    disco PAL (por defecto, ISO/DQVIII.iso)\n"
    "  --dir DIR                  carpeta de las restauradas (por defecto, cinematicas)\n"
    "  --calidad 720|1080|2160    altura de la imagen (por defecto, 1080)\n"
    "  --fps 25|60                cadencia original (por defecto) o interpolada a 60\n"
    "  --aspecto 16:9|4:3|todas   version de cada cinematica (por defecto, 16:9)\n"
    "  --solo NOMBRE,NOMBRE       solo esas\n"
    "  --perfil auto|eco|equilibrado|turbo   cuanto descansa la GPU; la calidad es la misma\n"
    "  --motor gpu|cpu            gpu: DirectML, cualquier marca (por defecto)\n"
    "  --adaptador NOMBRE         parte del nombre de la tarjeta\n"
    "  --hilos N                  con --motor cpu\n"
    "  --limite GB                lo que puede ocupar la carpeta (por defecto, 15)\n"
    "  --primeras N|auto          solo las N primeras de la aventura; auto: las que no daria tiempo a generar jugando\n"
    "  --acompanar                con el juego abierto, solo con lo que le sobra; acaba al cerrarlo\n"
    "  --con-bateria              acompanando, tambien sin enchufe\n"
    "  --maximo N                 solo las primeras N imagenes de cada una, para probar\n"
    "Las restauradas y los paquetes contienen video del juego: son para tu uso y no se pueden compartir.\n";

std::vector<std::string> split(const std::string &s) {
    std::vector<std::string> v;
    for (std::size_t a = 0, b; a <= s.size(); a = b + 1) if (b = std::min(s.find(',', a), s.size()); b > a) v.push_back(s.substr(a, b - a));
    return v;
}
std::string clock_text(double s) {
    char t[32];
    std::snprintf(t, sizeof t, "%d:%02d:%02d", static_cast<int>(s) / 3600, static_cast<int>(s) / 60 % 60, static_cast<int>(s) % 60);
    return t;
}
double gb(std::uint64_t b) { return static_cast<double>(b) / 1e9; }

int run(std::vector<std::string> args) {
    if (args.empty()) return std::fputs(kHelp, stdout), 2;
    const std::string what = args[0];
    std::string file;
    zing::Order o;
    o.iso = "ISO/DQVIII.iso", o.store = "cinematicas";
    bool repair = false, given = false, start = false;
#ifdef _WIN32
    wchar_t self[32768];
    GetModuleFileNameW(nullptr, self, 32768);
    o.tools = std::filesystem::path(self).parent_path() / "zing";
#endif
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string &a = args[i];
        if (a == "--reparar") { repair = true; continue; }
        if (a == "--acompanar") { o.accompany = true; continue; }
        if (a == "--con-bateria") { o.on_battery = true; continue; }
        if (a == "--sin-esperar-al-juego") { o.even_playing = true; continue; }
        if (a.rfind("--", 0) != 0 && file.empty()) { file = a; continue; }
        if (i + 1 >= args.size()) throw std::runtime_error("opcion desconocida o sin valor: " + a);
        const std::string name = a, &v = args[++i];
        int n = 0;
        const auto parsed = std::from_chars(v.data(), v.data() + v.size(), n);
        const bool number = parsed.ec == std::errc{} && parsed.ptr == v.data() + v.size() && n > 0;
        const auto bad = [&] { throw std::runtime_error("valor no valido para " + name + ": " + v); };
        if (name == "--iso") o.iso = util::from_utf8(v);
        else if (name == "--dir") o.store = util::from_utf8(v);
        else if (name == "--calidad") { if (!number || (n != 720 && n != 1080 && n != 2160)) bad(); o.height = n, given = true; }
        else if (name == "--fps") { if (!number || (n != 25 && n != 60)) bad(); o.fps = n, given = true; }
        else if (name == "--aspecto") { if (v != "16:9" && v != "4:3" && v != "todas" && v != "juego") bad(); o.aspect = v; }
        else if (name == "--solo") o.only = split(v);
        else if (name == "--adaptador") o.adapter = v;
        else if (name == "--hilos") { if (!number) bad(); o.threads = n; }
        else if (name == "--limite") { if (!number) bad(); o.limit = static_cast<std::uint64_t>(n) * 1'000'000'000; }
        else if (name == "--primeras") {
            if (v == "auto") { start = true; continue; }
            if (!number) bad(); o.leading = static_cast<std::uint32_t>(n); }
        else if (name == "--maximo") { if (!number) bad(); o.most = static_cast<std::uint32_t>(n); }
        else if (name == "--motor") { if (v != "gpu" && v != "cpu") bad(); o.cpu = v == "cpu"; }
        else if (name == "--perfil") {
            if (v == "auto") o.profile = zing::Profile::automatic;
            else if (v == "eco") o.profile = zing::Profile::eco;
            else if (v == "equilibrado") o.profile = zing::Profile::balanced;
            else if (v == "turbo") o.profile = zing::Profile::turbo;
            else bad();
        } else throw std::runtime_error("opcion desconocida: " + name);
    }
    zing::Store store(o.store);
    const auto chosen = [&](const zing::Index &i) { return (!given || (i.height == o.height && i.fps == o.fps)) && (o.only.empty() || std::find(o.only.begin(), o.only.end(), i.movie) != o.only.end()); };

    if (what == "gpus") {
        for (const auto &g : zing::gpus()) {
            const auto s = zing::gpu_state(g);
            std::printf("%s%s, %.1f GB, %.0f C, %.0f %% de potencia\n", g.name.c_str(), g.integrated ? " (integrada)" : "", gb(g.memory), s.temperature, s.power_percent);
        }
        return 0;
    }
    if (what == "estado") {
        for (const auto &i : store.all()) std::printf("%-12s %4dp a %d: %6u de %6u imagenes, %7.1f MB, %s\n", i.movie.c_str(), i.height, i.fps, i.done(), i.pictures, static_cast<double>(i.bytes()) / 1e6, i.model.c_str());
        const zing::Movies movies(o.iso);
        const auto e = zing::estimate(movies, store, o);
        std::printf("encargo %dp a %d, %s: %llu imagenes, faltan %llu, unos %.2f GB mas; la carpeta ocupa %.2f GB\n", o.height, o.fps, o.aspect.c_str(), static_cast<unsigned long long>(e.pictures), static_cast<unsigned long long>(e.missing), gb(e.bytes), gb(store.bytes()));
        for (const double rate : {1.0, 2.0}) {
            const auto s = zing::start_block(movies, store, o, rate);
            std::printf("antes de una aventura nueva, a %.0f imagen(es)/s jugando: %u cinematicas, faltan %u imagenes (minimo estricto %u)\n", rate, s.movies, s.missing, s.least);
        }
        return 0;
    }
    if (what == "generar") {
        if (start) o.leading = std::max(1u, zing::start_block(zing::Movies(o.iso), store, o, 1).movies);
        if (o.accompany) {  // sin ventana: lo que diga queda en la carpeta
            std::filesystem::create_directories(o.store);
            if (!freopen(util::to_utf8(o.store / "fondo.log").c_str(), "w", stdout)) return 1;
        }
        std::printf("Ctrl+C para cortar: lo hecho se conserva.\n");
        const auto r = zing::generate(o, cancel, [&](const zing::Status &s) {
            std::printf("%s cinematica=%s imagenes=%llu/%llu por_ciento=%.1f fps=%.2f queda=%s ocupado_gb=%.3f estimado_gb=%.2f carga=%.0f%% gpu_c=%.0f\n", s.state.c_str(), s.movie.c_str(), static_cast<unsigned long long>(s.done), static_cast<unsigned long long>(s.total),
                        s.total ? 100.0 * static_cast<double>(s.done) / static_cast<double>(s.total) : 100.0, s.fps, clock_text(s.seconds_left).c_str(), gb(s.bytes), gb(s.bytes_total), s.duty * 100, s.temperature);
            std::fflush(stdout);
        });
        std::printf("resultado=%s dispositivo=\"%s\" hechas=%llu repetidas=%llu ya_estaban=%llu bloques=%u pausas=%u segundos=%.1f inferencia=%.1f modelo=%s\n", r.cancelled ? "cancelado" : r.stopped.empty() ? "completo" : ("parado: " + r.stopped).c_str(), r.device.c_str(),
                    static_cast<unsigned long long>(r.made), static_cast<unsigned long long>(r.reused), static_cast<unsigned long long>(r.present), r.blocks, r.pauses, r.seconds, r.busy_seconds, r.model.c_str());
        return r.cancelled ? 3 : r.stopped.empty() ? 0 : 4;
    }
    if (what == "verificar") {
        std::size_t wrong = 0, blocks = 0;
        const zing::Movies movies(o.iso);
        for (auto &i : store.all()) {
            if (!chosen(i)) continue;
            const auto *m = movies.find(i.movie);
            if (!m || zing::source_hash(o.iso, *m) != i.source) { std::printf("%s: no corresponde a este disco\n", i.movie.c_str()), ++wrong; continue; }
            blocks += i.blocks.size();
            for (const auto first : store.verify(i, repair)) std::printf("%s %dp a %d: bloque %u danado\n", i.movie.c_str(), i.height, i.fps, first), ++wrong;
        }
        std::printf("bloques=%zu malos=%zu%s\n", blocks, wrong, wrong && repair ? " (se volveran a generar)" : "");
        return wrong ? 1 : 0;
    }
    const auto progress = [&](const std::string &movie, std::uint64_t done, std::uint64_t total) {
        static int shown = -1;
        if (const int p = static_cast<int>(done * 100 / std::max<std::uint64_t>(total, 1)); p != shown) shown = p, std::printf("%3d %% %s\n", p, movie.c_str()), std::fflush(stdout);
        return !cancel.load();
    };
    if ((what == "exportar" || what == "importar") && !file.empty()) {
        zing::PackReport r;
        if (what == "exportar") {
            std::vector<zing::Index> some;
            for (auto &i : store.all()) if (chosen(i)) some.push_back(std::move(i));
            r = store.export_pack(util::from_utf8(file), some, progress);
        } else r = store.import_pack(util::from_utf8(file), o.iso, zing::Movies(o.iso), o.limit, progress);
        for (const auto &n : r.notes) std::printf("aviso: %s\n", n.c_str());
        std::printf("bloques=%u ya_estaban=%u descartados=%u bytes=%llu%s\n", r.added, r.present, r.skipped, static_cast<unsigned long long>(r.bytes), r.cancelled ? " cancelado" : "");
        return r.cancelled ? 3 : r.skipped ? 1 : 0;
    }
    return std::fputs(kHelp, stdout), 2;
}
}

int main(int argc, char **argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    int n = 0;
    if (LPWSTR *w = CommandLineToArgvW(GetCommandLineW(), &n)) {
        args.clear();
        for (int i = 1; i < n; ++i) args.push_back(util::to_utf8(std::filesystem::path(w[i])));
        LocalFree(w);
    }
    SetConsoleCtrlHandler([](DWORD) -> BOOL { return cancel = true, Sleep(3000), TRUE; }, TRUE);
#endif
    try { return run(std::move(args)); }
    catch (const std::exception &e) { return std::fprintf(stderr, "ERROR: %s\n", e.what()), 1; }
}
