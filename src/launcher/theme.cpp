// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launcher/theme.hpp"
#include "launcher/config_file.hpp"

#include <charconv>
#include <cmath>

namespace alchemy::launcher {
namespace {
bool parse(const std::string &s, double &out) {
    const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size() && std::isfinite(out);
}
bool parse(const std::string &s, Color &out) {  // #RRGGBB o #RRGGBBAA
    std::uint32_t v = 0;
    if ((s.size() != 7 && s.size() != 9) || s[0] != '#') return false;
    const auto r = std::from_chars(s.data() + 1, s.data() + s.size(), v, 16);
    if (r.ec != std::errc{} || r.ptr != s.data() + s.size()) return false;
    if (s.size() == 7) v = v << 8 | 255;
    out = {static_cast<float>(v >> 24) / 255, static_cast<float>(v >> 16 & 255) / 255, static_cast<float>(v >> 8 & 255) / 255, static_cast<float>(v & 255) / 255};
    return true;
}
}

Theme load_theme(const std::filesystem::path &root, const std::string &name, std::vector<std::string> &notes) {
    Theme t;
    t.name = name, t.font = root / "external/charis-sil/CharisSIL-Regular.ttf";
    Values v;
    try { v = read_values(root / "temas" / util::from_utf8(name) / "tema.conf"); } catch (const std::exception &e) { notes.push_back(e.what()); }
    if (v.empty()) notes.push_back("tema " + name + ": sin tema.conf; se usan los valores de fábrica");
    const auto number = [&](const char *key, auto &to, double low, double high) {
        const auto it = v.find(key);
        if (it == v.end()) return;
        if (double d = 0; parse(it->second, d) && d >= low && d <= high) to = static_cast<std::remove_reference_t<decltype(to)>>(d);
        else notes.push_back(std::string("tema: ") + key + " = " + it->second + " no vale");
        v.erase(it);
    };
    const auto color = [&](const char *key, Color &to) {
        const auto it = v.find(key);
        if (it == v.end()) return;
        if (!parse(it->second, to)) notes.push_back(std::string("tema: ") + key + " = " + it->second + " no es un color #RRGGBBAA");
        v.erase(it);
    };
    const auto path = [&](const char *key, std::filesystem::path &to) {
        const auto it = v.find(key);
        if (it == v.end()) return;
        to = it->second.empty() ? std::filesystem::path() : root / util::from_utf8(it->second);
        v.erase(it);
    };
    path("logotipo", t.logo), path("fondo", t.background), path("fuente", t.font);
    if (const auto it = v.find("musica"); it != v.end()) t.music = it->second, v.erase(it);
    number("musica_volumen", t.music_volume, 0, 1), number("musica_entrada", t.music_in, 0, 30), number("musica_salida", t.music_out, 0, 30);
    number("fondo_ciclo", t.cycle, 10, 3600), number("fondo_ancho", t.zoom, 1, 3), number("fondo_centro", t.center, 0, 1);
    number("logotipo_arriba", t.logo_top, 0, 0.5), number("logotipo_alto", t.logo_height, 0.1, 0.6), number("logotipo_ancho", t.logo_width, 0.1, 1);
    number("menu_arriba", t.menu_top, 0.1, 0.8);
    number("transicion", t.fade, 0, 2), number("transicion_paso", t.slide, 0, 200), number("arranque", t.boot_fade, 0, 5);
    color("velo", t.veil), color("velo_menu", t.veil_menu), color("panel_arriba", t.panel_top), color("panel_abajo", t.panel_bottom);
    color("oro_claro", t.gold_light), color("oro", t.gold), color("oro_oscuro", t.gold_dark);
    color("texto", t.text), color("texto_apagado", t.text_dim), color("texto_elegido", t.text_selected), color("titulo", t.title), color("aviso", t.warning), color("seleccion", t.selection);
    color("cursor_hoja", t.blade), color("cursor_mango", t.grip);
    for (const auto &[k, x] : v) notes.push_back("tema: no se conoce «" + k + "»");
    return t;
}

void own_map(std::vector<std::uint32_t> &rgba, int &width, int &height) {
    width = 1536, height = 1024;
    rgba.resize(static_cast<std::size_t>(width) * height);
    const auto lattice = [](int x, int y, int period, std::uint32_t seed) {
        std::uint32_t h = static_cast<std::uint32_t>(((x % period) + period) % period) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u + seed * 2246822519u;
        h = (h ^ h >> 13) * 1274126177u;
        return static_cast<float>((h ^ h >> 16) & 0xFFFF) / 65535.0f;
    };
    const auto noise = [&](float u, float v, int cells, std::uint32_t seed) {  // u, de 0 a 1, da la vuelta
        float sum = 0, amp = 0.5f;
        for (int o = 0; o < 6; ++o, cells *= 2, amp *= 0.5f) {
            const float x = u * static_cast<float>(cells), y = v * static_cast<float>(cells) * 0.667f, fx = x - std::floor(x), fy = y - std::floor(y);
            const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
            const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy), k = seed + static_cast<float>(o);
            const auto at = [&](int a, int b) { return lattice(a, b, cells, static_cast<std::uint32_t>(k)); };
            sum += amp * ((at(ix, iy) * (1 - sx) + at(ix + 1, iy) * sx) * (1 - sy) + (at(ix, iy + 1) * (1 - sx) + at(ix + 1, iy + 1) * sx) * sy);
        }
        return sum;
    };
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(width), v = static_cast<float>(y) / static_cast<float>(height);
            const float land = noise(u, v, 5, 7) - 0.52f, relief = noise(u, v, 24, 40), paper = noise(u, v, 48, 90);
            Color c = land > 0 ? mix({0.74f, 0.58f, 0.36f, 1}, {0.50f, 0.36f, 0.19f, 1}, std::min(1.0f, land * 5 * relief * 2)) : mix({0.52f, 0.38f, 0.21f, 1}, {0.30f, 0.21f, 0.11f, 1}, std::min(1.0f, -land * 7));
            const float coast = std::max(0.0f, 1 - std::abs(land) * 140), wave = land < 0 && land > -0.06f ? std::max(0.0f, std::sin(land * 520)) * 0.14f : 0;
            c = mix(c, {0.20f, 0.12f, 0.05f, 1}, std::min(0.85f, coast + wave));
            const float k = 0.86f + paper * 0.28f;
            const auto b = [&](float f) { return static_cast<std::uint32_t>(std::clamp(f * k, 0.0f, 1.0f) * 255 + 0.5f); };
            rgba[static_cast<std::size_t>(y) * width + x] = b(c.r) | b(c.g) << 8 | b(c.b) << 16 | 0xFF000000u;
        }
}

}
