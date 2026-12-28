// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Ejecuta el ELF PAL en el intérprete del runtime, sin ventana ni código traducido, y graba el tráfico GS.
// No recompila nada. La ISO se lee en su sitio. Uso y límites: docs/TRAZAS_M0.md.
#include "ps2/generated.hpp"
#include "ps2/system.hpp"
#include "trace/gs_trace.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {
int usage() {
    std::fprintf(stderr, "alchemy_trace --elf F --iso F --salida F.gs [--desde VBLANK] [--campos N] [--limite VBLANK] [--reloj SEGUNDOS]\n"
                         "              [--tarjeta F] [--pulsar ESPEC]... [--eje ESPEC]... [--estado F] [--guardar-estado VBLANK:F] [--imagen F.ppm]\n");
    return 2;
}
bool write_ppm(const std::string &path) {
    std::vector<std::uint32_t> rgba;
    std::uint32_t w = 0, h = 0;
    if (!ps2::display_frame(rgba, w, h)) return false;
    std::FILE *f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fprintf(f, "P6\n%u %u\n255\n", w, h);
    for (const std::uint32_t c : rgba) {
        const unsigned char p[3] = {static_cast<unsigned char>(c), static_cast<unsigned char>(c >> 8), static_cast<unsigned char>(c >> 16)};
        std::fwrite(p, 1, 3, f);
    }
    return std::fclose(f) == 0;
}
}

int main(int argc, char **argv) {
    std::string elf, out, state, image;
    std::uint64_t first = 0, count = 50, limit = 0;
    auto &o = ps2::g_options;
    o.pal = true, o.rate_forced = true, o.interpret = true;
    o.rtc = 1166400000;  // reloj fijo (18-12-2006): dos ejecuciones deben dar la misma traza
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (i + 1 >= argc) return usage();
        const char *v = argv[++i];
        ps2::Press press;
        ps2::AxisPress axis;
        if (a == "--elf") elf = v;
        else if (a == "--iso") o.disc_path = v;
        else if (a == "--salida") out = v;
        else if (a == "--desde") first = std::strtoull(v, nullptr, 10);
        else if (a == "--campos") count = std::strtoull(v, nullptr, 10);
        else if (a == "--limite") limit = std::strtoull(v, nullptr, 10);
        else if (a == "--reloj") o.rtc = std::strtoll(v, nullptr, 10);
        else if (a == "--tarjeta") o.memcard_path = v;
        else if (a == "--estado") state = v;
        else if (a == "--imagen") image = v;
        else if (a == "--pulsar" && ps2::parse_press(v, press)) o.presses.push_back(press);
        else if (a == "--eje" && ps2::parse_axis(v, axis)) o.axis_presses.push_back(axis);
        else if (a == "--guardar-estado" && std::string(v).find(':') != std::string::npos) {
            const std::string s = v;
            o.save_state_frame = std::strtoull(s.c_str(), nullptr, 10), o.save_state_path = s.substr(s.find(':') + 1);
        } else return usage();
    }
    if (elf.empty() || out.empty() || o.disc_path.empty() || !count) return usage();
    if (!state.empty() && !first) return std::fprintf(stderr, "[traza] con --estado hace falta --desde: la traza empieza con una instantanea\n"), 2;
    // Un estado suelto no sabe qué tarjeta tenía el juego: con --estado la tarjeta se lee, pero nunca se escribe.
    if (!state.empty()) o.store_memcard = [](const std::uint8_t *, std::size_t) { return false; };
    o.max_frames = limit ? limit : first + count + 200;  // margen para el primer VBlank sin paquetes a medias

    alchemy::trace::GsTrace trace(out, first, count);
    if (trace.failed()) return std::fprintf(stderr, "[traza] no se puede escribir %s\n", out.c_str()), 1;
    ps2::gs::set_observer(&trace, false);
    o.on_vblank = [&] { if (trace.finished()) ps2::halt("traza completa"); };

    ps2::register_units(nullptr, 0);  // tabla vacía: todo va al intérprete, y los estados guardados tienen programa
    std::uint32_t entry = 0;
    if (!ps2::load_elf(elf, entry)) return std::fprintf(stderr, "[traza] ELF ilegible\n"), 1;
    ps2::boot(entry, {"SLES_539.74"});
    if (!state.empty() && !ps2::load_state(state)) return std::fprintf(stderr, "[traza] estado ilegible\n"), 1;
    const auto start = std::chrono::steady_clock::now();
    ps2::run();
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    ps2::gs::set_observer(nullptr, false);
    if (!image.empty() && !write_ppm(image)) std::fprintf(stderr, "[traza] no hay imagen que guardar\n");
    std::printf("vblanks=%llu grabados=%llu inicio=%llu bytes=%llu primitivas=%llu instantanea=%016llx segundos=%.1f motivo=\"%s\"\n",
                static_cast<unsigned long long>(ps2::frame_count()), static_cast<unsigned long long>(trace.recorded()),
                static_cast<unsigned long long>(trace.started_at()), static_cast<unsigned long long>(trace.bytes()),
                static_cast<unsigned long long>(ps2::primitives_drawn()), static_cast<unsigned long long>(trace.snapshot_hash()), seconds, ps2::halt_reason().c_str());
    return trace.finished() && !trace.failed() ? 0 : 1;
}
