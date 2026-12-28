// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// ZING sin datos del juego: cadencia de 60, almacén, vídeo y lo que el juego cuenta al generador. Con --inyectar, un índice falso: tiene que fallar.
#include "util/files.hpp"
#include "util/sleep.hpp"
#include "zing/clip.hpp"
#include "zing/playing.hpp"
#include "zing/store.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace alchemy;
namespace {
int bad = 0;
void check(bool ok, const char *what) {
    if (!ok) ++bad, std::printf("MAL %s\n", what);
}

void cadence() {
    // 25 a 60: la imagen k está en k/60 s, que es la original 5k/12. Ni una duración distinta ni un salto irregular.
    for (std::uint32_t n : {1u, 2u, 5u, 150u, 184u, 625u, 2825u, 12267u}) {
        const std::uint32_t out = zing::pictures_at(n, 60);
        check(out >= n * 12 / 5 && out - n * 12.0 / 5 < 1, "la duracion a 60");
        std::uint32_t whole = 0;
        for (std::uint32_t k = 0; k < out; ++k) {
            check(k * 5 / 12 < n, "ninguna imagen cae fuera");
            if (k) check(k * 5 - (k - 1) * 5 == 5, "paso constante de 5/12");
            whole += k * 5 % 12 == 0;
        }
        check(whole == (out + 11) / 12, "una de cada doce es la original exacta");
    }
    check(zing::pictures_at(77, 25) == 77, "a 25, las mismas");
    check(zing::width_for("P01_W", 1080) == 1920 && zing::width_for("P01", 1080) == 1440 && zing::width_for("P01_W", 2160) == 3840 && zing::width_for("P01_W", 720) == 1280, "relacion de aspecto");
}

void store(const std::filesystem::path &dir, bool inject) {
    std::filesystem::remove_all(dir);
    zing::Store s(dir);
    zing::Index i{"PRUEBA_W", std::string(64, 'a'), "modelo", zing::kVersion, 120, 1920, 1080, 25, {}};
    const util::Bytes a(1000, 1), b(2000, 2);
    s.add(i, 50, 50, b), s.add(i, 0, 50, a);
    auto j = s.load("PRUEBA_W", 1080, 25);
    check(j && j->done() == 100 && !j->complete() && j->blocks[0].first == 0 && j->bytes() == 3000, "indice en orden");
    check(!s.load("PRUEBA_W", 1080, 60) && !s.load("PRUEBA_W", 720, 25), "cada tamano y cadencia, aparte");
    check(j && j->at(49)->first == 0 && j->at(50)->first == 50 && !j->at(100), "a que bloque pertenece cada imagen");
    check(j && s.read(*j, j->blocks[1]) == b, "se lee lo guardado");
    if (!j) return;
    util::Bytes broken = a;
    broken[500] ^= 1;
    util::write_atomic(s.file(*j, j->blocks[0]), broken, util::Overwrite::yes);
    check(s.verify(*j, false).size() == 1 && s.verify(*j, true).size() == 1 && s.load("PRUEBA_W", 1080, 25)->done() == 50, "un bit cambiado se detecta y se descarta");
    std::string text = j->text();
    check(zing::parse_indexes(text).size() == 1, "el indice se vuelve a leer");
    int refused = 0;
    const std::pair<const char *, const char *> lies[] = {{"imagenes 120", "imagenes 60"}, {"tamano 1920", "tamano 99999"}, {"cadencia 25", "cadencia 24"}, {"SLES-53974", "SLUS-21207"}, {"bloque 50 50", "bloque 50 4000000000"}, {"fin", "f"}, {"cinematica PRUEBA_W", "cinematica ../../x"}};
    for (const auto &[from, to] : lies) {
        std::string t = text;
        const auto at = t.find(from);
        if (at == std::string::npos) { check(false, from); continue; }
        t.replace(at, std::strlen(from), to);
        try { zing::parse_indexes(t); check(false, to); } catch (const std::exception &) { ++refused; }
    }
    check(refused == static_cast<int>(std::size(lies)) + (inject ? 1 : 0), "los indices falsos se rechazan");
    std::filesystem::remove_all(dir);
}

void clip(const std::filesystem::path &file) {
    constexpr int w = 1280, h = 720;
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(w) * h * 3), nv12;
    const auto paint = [&](int t) { for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) { auto *p = &rgb[(static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)) * 3]; p[0] = static_cast<std::uint8_t>((x + t * 4) * 255 / (w + 40)), p[1] = static_cast<std::uint8_t>(y * 255 / h), p[2] = static_cast<std::uint8_t>(128 + 100 * std::sin((x + y) / 60.0)); } };
    {
        zing::ClipWriter out(file, w, h, 75);
        for (int t = 0; t < 10; ++t) paint(t), zing::rgb_to_nv12(rgb.data(), w, h, nv12), out.add(nv12.data());
        out.finish();
    }
    zing::ClipReader in(file);
    int n = 0;
    double worst = 0;
    std::vector<std::uint32_t> back(static_cast<std::size_t>(w) * h);
    while (in.next(nv12)) {
        paint(n++), zing::nv12_to_rgba(nv12.data(), w, h, back.data());
        double e = 0;
        for (std::size_t i = 0; i < back.size(); ++i) for (int c = 0; c < 3; ++c) { const int d = static_cast<int>(back[i] >> (8 * c) & 255) - rgb[i * 3 + static_cast<std::size_t>(c)]; e += d * d; }
        worst = std::max(worst, e / static_cast<double>(back.size() * 3));
    }
    // Reducir: un degradado sigue siéndolo, y un color liso no cambia.
    paint(0), zing::rgb_to_nv12(rgb.data(), w, h, nv12);
    int rw = w, rh = h;
    zing::reduce_nv12(nv12, rw, rh, 961, 541);
    back.resize(static_cast<std::size_t>(rw) * static_cast<std::size_t>(rh)), zing::nv12_to_rgba(nv12.data(), rw, rh, back.data());
    double off = 0;
    for (int y = 0; y < rh; ++y) for (int x = 0; x < rw; ++x) {
        const auto *p = &rgb[(static_cast<std::size_t>(y * h / rh) * w + static_cast<std::size_t>(x * w / rw)) * 3];
        for (int c = 0; c < 3; ++c) off += std::abs(static_cast<int>(back[static_cast<std::size_t>(y * rw + x)] >> (8 * c) & 255) - p[c]);
    }
    check(rw == 960 && rh == 540 && off / (3.0 * rw * rh) < 1.5, "reducir conserva la imagen");
    nv12.assign(static_cast<std::size_t>(w) * h * 3 / 2, 77), rw = w, rh = h, zing::reduce_nv12(nv12, rw, rh, 700, 394);
    check(std::all_of(nv12.begin(), nv12.end(), [](std::uint8_t v) { return v == 77; }), "un color liso, igual");
    rw = w, rh = h, nv12.assign(static_cast<std::size_t>(w) * h * 3 / 2, 5), zing::reduce_nv12(nv12, rw, rh, 1920, 1080);
    check(rw == w && rh == h, "nunca amplia");
    check(n == 10 && in.width() == w && in.height() == h, "el video conserva sus imagenes y su tamano");
    check(worst < 6.5, "y se parece a lo que se guardo (mas de 40 dB)");
    std::filesystem::remove(file);
}

void playing() {
    check(!zing::Playing::now() && !zing::Playing::health(), "sin partida no hay nada");
    {
        zing::Playing p;
        for (int k = 0; k < 60; ++k) p.field(util::now_ns(), k == 40 ? 1.5 : 15, static_cast<std::uint64_t>(k / 20), 0.9, k > 30, k > 40, "P01_W");
        const auto h = zing::Playing::health();
        check(zing::Playing::now() && h && h->fields == 60 && h->troubles == 2 && h->movie && h->wide && h->slack_ms == 1.5f && std::string(h->last) == "P01_W", "el generador ve lo que cuenta el juego, con el peor margen reciente");
    }
    check(!zing::Playing::now(), "y se entera de que se ha cerrado");
}
}

int main(int argc, char **argv) {
    const std::filesystem::path base = argc > 1 && std::strcmp(argv[1], "--inyectar") ? argv[1] : "zing_prueba_unidad";
    const bool inject = argc > 1 && !std::strcmp(argv[argc - 1], "--inyectar");
    std::filesystem::create_directories(base);
    cadence(), store(base / "almacen", inject);
#ifdef _WIN32
    clip(base / "prueba.mp4"), playing();
#endif
    std::filesystem::remove_all(base);
    std::printf(bad ? "%d fallos\n" : "ok\n", bad);
    return bad != 0;
}
