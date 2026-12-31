// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launcher/settings.hpp"
#include "launcher/config_file.hpp"
#include "launcher/version.hpp"

#include <charconv>

namespace alchemy::launcher {
namespace {
// Una sola lista para leer y para escribir. `f(clave, campo, nombres...)`: con nombres, el valor es la posición; sin ellos, número, sí/no o texto.
template <typename S, typename F> void each(S &s, F &&f) {
    f("modo_mejorado", s.enhanced), f("textos_hd", s.hd_text), f("formato_16_9", s.wide), f("vsync", s.vsync), f("musica_menus", s.menu_music);
    f("generar_con_bateria", s.on_battery), f("vibracion", s.vibration), f("camara_horizontal_invertida", s.camera_x), f("camara_vertical_invertida", s.camera_y), f("camara_elegida", s.camera_chosen), f("start_clasico", s.classic_start), f("mostrar_fps", s.show_fps), f("bienvenida_vista", s.welcomed), f("aviso_legal_aceptado", s.legal);
    f("iso", s.iso), f("tema", s.theme), f("versiones", s.releases);
    f("fps", s.fps, {30, 40, 50, 60}), f("salida", s.output, {0, 720, 900, 1080, 1440, 2160}), f("escala", s.scale, {1, 2}), f("volumen", s.volume, {});
    f("cinematicas", s.movies, {0, 720, 1080, 2160}), f("cinematicas_fps", s.movies_fps, {25, 60});
    f("pantalla", s.display, {"completa", "sin-bordes", "ventana"}), f("api", s.api, {"auto", "vulkan", "d3d12", "d3d11"}), f("filtro", s.filter, {"bilineal", "lanczos", "fsr1"});
    f("iconos", s.icons, {"auto", "xbox", "playstation", "nintendo", "teclado"}), f("cinematicas_fondo", s.background, {"no", "eco", "equilibrado", "turbo"});
}

struct Reader {
    const Values &v;
    std::vector<std::string> &notes;
    const std::string *find(const char *key) const { const auto it = v.find(key); return it == v.end() ? nullptr : &it->second; }
    void bad(const char *key) const { notes.push_back(std::string("configuracion: ") + key + " no vale; se usa el de fabrica"); }
    void operator()(const char *key, bool &to) const { if (const auto *s = find(key)) *s == "si" ? void(to = true) : *s == "no" ? void(to = false) : bad(key); }
    void operator()(const char *key, std::string &to) const { if (const auto *s = find(key)) to = *s; }
    void operator()(const char *key, int &to, std::initializer_list<int> allowed) const {
        const auto *s = find(key);
        if (!s) return;
        int n = 0;
        const auto r = std::from_chars(s->data(), s->data() + s->size(), n);
        bool ok = r.ec == std::errc{} && r.ptr == s->data() + s->size() && (allowed.size() != 0 || (n >= 0 && n <= 100));
        if (allowed.size()) ok = ok && std::find(allowed.begin(), allowed.end(), n) != allowed.end();
        ok ? void(to = n) : bad(key);
    }
    template <typename E> void operator()(const char *key, E &to, std::initializer_list<const char *> names) const {
        const auto *s = find(key);
        if (!s) return;
        int i = 0;
        for (const char *n : names) { if (*s == n) return void(to = static_cast<E>(i)); ++i; }
        bad(key);
    }
};
struct Writer {
    Values &v;
    void operator()(const char *key, bool on) const { v[key] = on ? "si" : "no"; }
    void operator()(const char *key, const std::string &s) const { v[key] = s; }
    void operator()(const char *key, int n, std::initializer_list<int>) const { v[key] = std::to_string(n); }
    template <typename E> void operator()(const char *key, E e, std::initializer_list<const char *> names) const { v[key] = *(names.begin() + static_cast<int>(e)); }
};
}

Settings Settings::load(const std::filesystem::path &file, std::vector<std::string> &notes) {
    Settings s;
    try {
        const Values v = read_values(file);
        each(s, Reader{v, notes});
        if (const auto it = v.find("idioma"); it != v.end())
            for (int i = 0; i < kLanguages; ++i) if (it->second == language_code(static_cast<Language>(i))) s.language = static_cast<Language>(i);
    } catch (const std::exception &e) { notes.push_back(std::string("configuracion: ") + e.what()); }
    if (s.releases.empty()) s.releases = kReleases;
    if (s.theme.empty() || s.theme.find_first_of("/\\:.") != std::string::npos) s.theme = "aventura";
    return s;
}

void Settings::save(const std::filesystem::path &file) const {
    Values v;
    each(*this, Writer{v});
    if (releases == kReleases) v["versiones"] = "";  // la de fábrica no se escribe: así puede cambiar con el programa
    v["idioma"] = language ? language_code(*language) : "auto";
    write_values(file, v, "DQ8 Native Recomp. Lo escribe el menú de opciones.");
}

}
