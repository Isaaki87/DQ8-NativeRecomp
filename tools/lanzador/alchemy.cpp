// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Línea de órdenes de Alchemy. Uso: docs/LANZADOR_F2.md.
#include "ee/native_code.hpp"
#include "gfx/window.hpp"
#include "launcher/app.hpp"
#include "launcher/builder.hpp"
#include "launcher/version.hpp"
#include "memcard/memcard.hpp"
#include "save/adventure_save.hpp"
#include "session/session.hpp"
#include "util/lock.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

using namespace alchemy;

namespace {

int usage() {
    std::fprintf(stderr, "alchemy jugar [--modulo aventura.dll] OPCIONES\n%s"
                         "alchemy lanzador [--jugar] [--iso F] [--guion F] [--datos DIR] [--perfil NOMBRE] [--tema NOMBRE] [--idioma es|en|fr|de|it] [--ventana ANCHOxALTO]   el menu; sin argumentos, lo mismo\n"
                         "alchemy preparar --iso F [--datos DIR] [--acepto-aviso-legal]   recompila el juego sin ventana (docs/RECOMPLAUNCHER.md)\n"
                         "alchemy tarjeta crear F | listar F | exportar F PARTIDA F.psu | importar F ORIGEN [--partida NOMBRE] [--sobrescribir]\n"
                         "alchemy version\n"
                         "alchemy estado listar DIR_PERFIL | ver F.alcsave\n", launch::options_help());
    return 2;
}

int play(const std::vector<std::string> &args) {
    launch::LaunchConfig config;
    auto errors = launch::parse(args, config);
    if (errors.empty()) errors = launch::validate(config);
    for (const auto &e : errors) std::fprintf(stderr, "error: %s\n", e.c_str());
    if (!errors.empty()) return 2;
    std::sort(config.states.begin(), config.states.end(), [](const auto &a, const auto &b) { return a.vblank < b.vblank; });
    session::Result r;
    if (config.graphics.window) {
        // La ventana vive en el hilo principal; el juego, en el suyo. La ventana no sabe del juego: sirve para el futuro lanzador.
        gfx::Window window;
        std::string error;
        if (!window.open("DQ8 Native Recomp", 1280, 720, config.graphics.fullscreen, error)) return std::fprintf(stderr, "error: %s\n", error.c_str()), 1;
        std::atomic<bool> finished{false};
        std::thread game([&] { r = session::run(config, &window), finished = true; });
        window.pump([&] { return finished.load(); });
        game.join();
    } else r = session::run(config);
    for (const auto &e : r.events) std::printf("evento vblank=%llu %s \"%s\"\n", static_cast<unsigned long long>(e.vblank), e.what.c_str(), e.detail.c_str());
    std::printf("graficos=%s\n", r.graphics.c_str());
    std::printf("audio=%s\n", r.audio.c_str());
    std::printf("motor=%s vu1_traducidas=%llu vu1_interpretadas=%llu\n", r.engine.c_str(), static_cast<unsigned long long>(r.vu1_translated), static_cast<unsigned long long>(r.vu1_interpreted));
    std::printf("resultado=%s vblank=%llu huella=%s error=\"%s\"\n", r.ok ? "ok" : "error", static_cast<unsigned long long>(r.vblank), r.state_hash.c_str(), r.error.c_str());
    return r.ok ? 0 : 1;
}

int card(std::vector<std::string> a) {
    bool replace = false;
    std::string only;
    for (std::size_t i = 0; i < a.size();) {
        if (a[i] == "--sobrescribir") replace = true, a.erase(a.begin() + static_cast<std::ptrdiff_t>(i));
        else if (a[i] == "--partida" && i + 1 < a.size()) only = a[i + 1], a.erase(a.begin() + static_cast<std::ptrdiff_t>(i), a.begin() + static_cast<std::ptrdiff_t>(i) + 2);
        else ++i;
    }
    if (a.size() < 2) return usage();
    const auto path = util::from_utf8(a[1]);
    if (a[0] == "crear" && a.size() == 2) {
        util::write_atomic(path, memcard::Card::formatted().image(), util::Overwrite::no);
        return 0;
    }
    memcard::Card c = memcard::Card::open(path);
    if (a[0] == "listar" && a.size() == 2) {
        for (const auto &s : c.saves()) {
            const auto log = memcard::dq8_log(s.name);
            std::printf("%s ficheros=%zu bytes=%llu diario=%s huella=%s\n", s.name.c_str(), s.files, static_cast<unsigned long long>(s.bytes), log ? std::to_string(*log + 1).c_str() : "-",
                        util::hex(save::hash128(memcard::to_psu(c.extract(s.name)))).c_str());
        }
        std::printf("libre=%llu ecc_malos=%zu\n", static_cast<unsigned long long>(c.free_bytes()), c.bad_ecc_pages());
        return 0;
    }
    if (a[0] == "exportar" && a.size() == 4) {
        const auto s = c.extract(a[2]);
        memcard::require_dq8_pal(s);
        util::write_atomic(util::from_utf8(a[3]), memcard::to_psu(s), replace ? util::Overwrite::yes : util::Overwrite::no);
        return 0;
    }
    if (a[0] == "importar" && a.size() == 3) {
        const util::ProfileLock lock(std::filesystem::absolute(path).parent_path());  // ninguna partida en marcha con esta tarjeta
        c = memcard::Card::open(path);
        const auto data = util::read_file(util::from_utf8(a[2]), 16u << 20);
        std::vector<memcard::Save> found;
        if (data.size() == memcard::kRawBytes || data.size() == memcard::kPlainBytes) {
            const auto other = memcard::Card::parse(data);
            for (const auto &s : other.saves())
                if (only.empty() ? memcard::dq8_log(s.name).has_value() : s.name == only) found.push_back(other.extract(s.name));
        } else found.push_back(memcard::from_psu(data));
        if (found.empty()) throw std::runtime_error("no hay ninguna partida de DQ8 PAL que importar");
        const auto before = c.image();
        for (const auto &s : found) memcard::require_dq8_pal(s), c.insert(s, replace);
        if (replace) {  // la tarjeta anterior queda al lado
            auto old = path;
            old += ".anterior";
            util::write_atomic(old, before, util::Overwrite::yes);
        }
        util::write_atomic(path, c.image(), util::Overwrite::yes);
        for (const auto &s : found) std::printf("importada %s\n", s.name.c_str());
        return 0;
    }
    return usage();
}

int state(const std::vector<std::string> &a) {
    if (a.size() != 2) return usage();
    const auto show = [](const std::string &name, const util::Bytes &file) {
        save::Info i;
        (void)save::unpack(file, i);
        std::printf("%s serie=%s region=%s runtime=%s version=%u elf=%s vblank=%llu perfil=\"%s\" bytes=%zu sin_comprimir=%llu integro=si\n", name.c_str(), i.identity.serial.c_str(), i.identity.region.c_str(),
                    i.identity.runtime.c_str(), i.identity.state_version, util::hex(i.identity.elf).c_str(), static_cast<unsigned long long>(i.vblank), i.profile.c_str(), file.size(), static_cast<unsigned long long>(i.raw_bytes));
    };
    if (a[0] == "ver") return show(a[1], util::read_file(util::from_utf8(a[1]), 300u << 20)), 0;
    if (a[0] != "listar") return usage();
    const save::Slots slots(util::from_utf8(a[1]));
    int bad = 0;
    for (const auto &s : slots.list())
        try { show(s, slots.read(s)); } catch (const std::exception &e) { std::printf("%s danado: %s\n", s.c_str(), e.what()), ++bad; }
    return bad ? 1 : 0;
}

std::vector<std::string> arguments(int argc, char **argv) {
#ifdef _WIN32
    // argv llega en la página de códigos del sistema; los nombres con acentos necesitan la línea original.
    (void)argc, (void)argv;
    int n = 0;
    wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &n);
    std::vector<std::string> out;
    for (int i = 1; i < n; ++i) {
        std::string s(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr)), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, s.data(), static_cast<int>(s.size()), nullptr, nullptr);
        s.pop_back();
        out.push_back(std::move(s));
    }
    LocalFree(wide);
    return out;
#else
    return {argv + 1, argv + argc};
#endif
}

}

int main(int argc, char **argv) {
    auto args = arguments(argc, argv);
#ifdef _WIN32
    // Es un programa de ventana: si se llama desde una consola y no se ha redirigido la salida, escribe en ella.
    if (!args.empty() && !GetStdHandle(STD_OUTPUT_HANDLE) && AttachConsole(ATTACH_PARENT_PROCESS)) (void)std::freopen("CONOUT$", "w", stdout), (void)std::freopen("CONOUT$", "w", stderr);
#endif
    if (!args.empty() && args.front() == "jugar") {  // la aventura preparada por Alchemy Builder, o la que se diga
        const auto at = std::find(args.begin(), args.end(), "--modulo");
        const bool given = at != args.end() && at + 1 != args.end();
        const auto why = ee::load_module(given ? util::from_utf8(at[1]) : launcher::find_places().module());
        if (given && !why.empty()) return std::fprintf(stderr, "error: %s\n", why.c_str()), 2;
        if (given) args.erase(at, at + 2);
    }
    if (args.empty() || args.front() == "lanzador") {
        if (!args.empty()) args.erase(args.begin());
        return launcher::run(args);
    }
    if (args.front() == "version") return std::printf("%s\n", launcher::kVersion), 0;
    const std::string command = args.front();
    args.erase(args.begin());
    try {
        if (command == "jugar") return play(args);
        if (command == "preparar") return launcher::prepare(args);
        if (command == "tarjeta") return card(args);
        if (command == "estado") return state(args);
    } catch (const std::exception &e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return usage();
}
