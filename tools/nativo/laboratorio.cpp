// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Laboratorio diferencial: continúa un mismo estado con cualquier motor. No es el lanzador y no toca partidas: la tarjeta
// se lee de una copia y lo que el juego escriba en ella se queda en memoria, salvo que --tarjeta-salida pida un fichero nuevo. Los estados los escribe en bruto y no los
// admite Adventure Save, que sigue rechazando los de otro motor.
#include "audio/device.hpp"
#include "audio/wav.hpp"
#include "ee/native_code.hpp"
#include "gfx/gs_host.hpp"
#include "gfx/window.hpp"
#include "cadence/cadence.hpp"
#include "ps2/generated.hpp"
#include "ps2/gs_observer.hpp"
#include "ps2/memory.hpp"
#include "session/section_hashes.hpp"
#include "trace/gs_trace.hpp"
#include "util/files.hpp"
#include "util/sleep.hpp"
#include "whack/whack.hpp"
#include "vigilante.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <thread>

using namespace alchemy;

namespace {
constexpr std::uint64_t kLead = 10;  // VBlank dibujados antes de cada imagen o traza cuando se avanza sin dibujar

// Una posicion de la memoria del juego: "3e0298>270>24" lee el puntero de 3e0298, le suma 270, lee el puntero y suma 24.
struct Place {
    std::uint32_t base = 0;
    std::vector<std::uint32_t> steps;
    std::uint8_t *resolve() const {
        std::uint32_t at = base;
        for (const auto step : steps) {
            if (at == 0 || at + 4 > ps2::kRamSize) return nullptr;
            at = *reinterpret_cast<const std::uint32_t *>(ps2::g_ram + at) + step;
        }
        return at != 0 && at + 4 <= ps2::kRamSize ? ps2::g_ram + at : nullptr;
    }
};
std::vector<std::string> split(const std::string &s, char by) {
    std::vector<std::string> out;
    std::stringstream in(s);
    for (std::string part; std::getline(in, part, by);) out.push_back(part);
    return out;
}
Place place(const std::string &s) {
    Place p;
    for (bool first = true; const auto &part : split(s, '>')) {
        const auto v = static_cast<std::uint32_t>(std::stoul(part, nullptr, 16));
        if (first) p.base = v;
        else p.steps.push_back(v);
        first = false;
    }
    return p;
}
}

int main(int argc, char **argv) try {
    std::map<std::string, std::string> a;
    for (int i = 1; i + 1 < argc; i += 2) a[argv[i]] = argv[i + 1];
    if (argc % 2 == 0 || a["--elf"].empty() || a["--iso"].empty() || a["--parar"].empty()) {
        std::fprintf(stderr, "alchemy_lab --elf F --iso F --parar V [--cpu interprete|sse2|sse41|avx2] [--estado F] [--tarjeta F] [--mando F]\n"
                             "  [--huellas N:F] [--tiempos F] [--sin-dibujo 1] [--fotogramas N:DIR] [--guardar V:F] [--sin-traducir F] [--tarjeta-salida F] [--idioma N]\n"
                             "  [--vu1 1] [--grabar-vu1 DIR] [--traza DESDE:CAMPOS:F.gs]\n"
                             "  [--audio F.wav] [--lecturas F] [--gs vulkan|d3d12|d3d11] [--hilos 1|2|3] [--escala CUARTOS] [--textos hd]\n"
                             "  [--sonda F --direcciones a,b>c,...] anota 32 bits de cada posicion por campo; [--ram V,V:PREFIJO] copia la RAM en esos campos\n"
                             "  [--cadencia 30|40|50|60|repetir|verificar|redibujar] con --gs: el Modo PC (docs/CADENCIA_60.md); [--fps N] para repetir\n"
                             "     [--imagenes DESDE:HASTA:DIR] [--huella-imagenes 1] [--registro-imagenes F]\n"
                             "     [--ventana 1] a tiempo real y en pantalla, con teclado o mando, tambien sin --cadencia; [--volumen 0..100]; [--presentadas F]\n"
                             "  [--vigilar a,b,...:F] quien escribe en esas posiciones; con --cpu interprete da la instruccion exacta\n"
                             "  [--forzar a>b=VALOR,...] SOLO ENSAYOS: escribe 32 bits en cada campo, o hasta [--forzar-hasta V], y cambia el juego\n"
                             "  [--whack clave=valor;clave=valor] ordenes de WHACK, en cuanto hay partida\n"
                             "  [--sonido 1] a 50 campos por segundo y por la tarjeta de sonido, sin volumen: cuenta los cortes\n");
        return 2;
    }
    const auto pair = [&](const char *key) {
        const std::string v = a[key];
        const auto c = v.find(':');
        return v.empty() ? std::pair<std::uint64_t, std::string>{} : std::pair{std::stoull(v.substr(0, c)), v.substr(c + 1)};
    };
    auto &o = ps2::g_options;
    o.pal = o.rate_forced = o.interpret = true;
    o.rtc = 1166400000;
    o.disc_path = a["--iso"], o.memcard_path = a["--tarjeta"], o.misses_path = a["--sin-traducir"], o.max_frames = std::stoull(a["--parar"]);
    if (!a["--idioma"].empty()) o.osd_language = std::stoi(a["--idioma"]);  // el de la consola: 1 inglés, 2 francés, 3 español, 4 alemán, 5 italiano
    // Solo con --tarjeta-salida, y nunca sobre un fichero que ya exista: la de entrada no se toca.
    const std::string card_out = a["--tarjeta-salida"];
    if (!card_out.empty() && std::filesystem::exists(card_out)) return std::fprintf(stderr, "--tarjeta-salida: ya existe\n"), 2;
    o.store_memcard = [card_out](const std::uint8_t *data, std::size_t size) {
        if (card_out.empty()) return true;
        std::ofstream out(card_out, std::ios::binary | std::ios::trunc);
        return static_cast<bool>(out.write(reinterpret_cast<const char *>(data), static_cast<std::streamsize>(size)));
    };
    const auto [frames, frames_dir] = pair("--fotogramas");
    if (frames) o.frames_dir = frames_dir, o.frame_every = static_cast<std::uint32_t>(frames);
    const std::string cpu = a["--cpu"].empty() ? "avx2" : a["--cpu"];
    if (cpu == "interprete") ps2::register_units(nullptr, 0);
    else ee::register_native(cpu == "sse2" ? launch::Simd::sse2 : cpu == "sse41" ? launch::Simd::sse41 : launch::Simd::avx2);
    if (a["--vu1"] == "1") ee::register_vu1();
    o.vu_record_dir = a["--grabar-vu1"];
    ps2::time_vu_programs() = !a["--tiempos"].empty() && a["--medir-vu1"] != "0";  // dos consultas de reloj por programa: hasta una cuarta parte de ese hilo
    std::map<std::uint64_t, int> pad;
    if (!a["--mando"].empty()) {
        std::ifstream in(a["--mando"]);
        for (std::uint64_t v; in >> v;) in >> pad[v];
    }
    const auto trace = pair("--huellas"), keep = pair("--guardar");
    std::ofstream hashes(trace.second), times(a["--tiempos"]);
    std::ofstream probe(a["--sonda"]);
    std::vector<Place> probed;
    for (const auto &d : split(a["--direcciones"], ',')) probed.push_back(place(d));
    std::vector<std::pair<Place, std::uint32_t>> forced;
    for (const auto &f : split(a["--forzar"], ',')) forced.emplace_back(place(f.substr(0, f.find('='))), static_cast<std::uint32_t>(std::stoul(f.substr(f.find('=') + 1), nullptr, 16)));
    const std::uint64_t forced_until = a["--forzar-hasta"].empty() ? UINT64_MAX : std::stoull(a["--forzar-hasta"]);
    std::set<std::uint64_t> dumps;
    const std::string dump_spec = a["--ram"], dump_prefix = dump_spec.substr(dump_spec.find(':') + 1);
    for (const auto &v : split(dump_spec.substr(0, dump_spec.find(':')), ',')) dumps.insert(std::stoull(v));
    std::optional<whack::Whack> whack;
    std::vector<std::string> whack_orders = split(a["--whack"], ';'), whack_errors;
    std::unique_ptr<trace::GsTrace> recorder;
    const auto [trace_from, trace_rest] = pair("--traza");
    if (trace_from) {
        const auto c = trace_rest.find(':');
        recorder = std::make_unique<trace::GsTrace>(trace_rest.substr(c + 1), trace_from, std::stoull(trace_rest.substr(0, c)));
        ps2::gs::set_observer(recorder.get(), false);
    }
    // Con GPU, el dibujo lo hace AlchemyGS; un estado de software se rehace en ella desde el GS del runtime.
    std::ofstream shown;  // instante de reloj de cada presentacion y de cada campo
    std::vector<std::pair<std::uint64_t, std::uint64_t>> field_times;
    std::unique_ptr<gfx::GsHost> host;
    std::unique_ptr<cadence::Cadence> cadence;
    gfx::Window window;
    std::atomic<bool> finished_run{false};
    std::jthread pump;
    const bool windowed = a["--ventana"] == "1" && !a["--gs"].empty();
    if (windowed) {
        std::promise<std::string> opened;
        pump = std::jthread([&] {
            std::string error;
            const bool ok = window.open("Alchemy, laboratorio", 1280, 720, false, error);
            opened.set_value(ok ? "" : error);
            if (ok) window.pump([&] { return finished_run.load(); });
        });
        if (const auto error = opened.get_future().get(); !error.empty()) throw std::runtime_error(error);
        a["--sonido"] = "1";
    }
    if (const std::string gs = a["--gs"]; !gs.empty()) {
        launch::Graphics g;
        g.hardware = true, g.shader_cache = "cache/shaders";
        g.api = gs == "vulkan" ? launch::GpuApi::vulkan : gs == "d3d12" ? launch::GpuApi::d3d12 : launch::GpuApi::d3d11;
        if (!a["--hilos"].empty()) g.threads = static_cast<unsigned>(std::stoul(a["--hilos"]));
        g.hd_text = a["--textos"] == "hd";
        if (!a["--escala"].empty()) g.scale_quarters = static_cast<std::uint32_t>(std::stoul(a["--escala"]));
        if (frames) g.frames_every = frames, g.frames = frames_dir, o.frame_every = 0, o.frames_dir.clear();
        const std::string rate = a["--cadencia"];
        if (!rate.empty()) g.threads = 2, g.experience = launch::Experience::pc;  // el hilo del VU1 lo pone la cadencia
        host = std::make_unique<gfx::GsHost>(g, windowed ? &window : nullptr);
        if (!a["--presentadas"].empty()) shown.open(a["--presentadas"]), host->on_shown([&](std::uint64_t ns, std::uint64_t id) { shown << "imagen " << ns << ' ' << id << '\n'; });
        std::string error;
        if (!host->start(error)) throw std::runtime_error(error);
        if (!rate.empty()) {
            cadence::Options c;
            const bool number = std::isdigit(static_cast<unsigned char>(rate[0]));
            if (const auto fps = number ? rate : a["--fps"]; !fps.empty()) c.fps = static_cast<unsigned>(std::stoul(fps));
            c.blend = number, c.redraw = rate == "redibujar", c.verify = c.redraw || rate == "verificar", c.hash = a["--huella-imagenes"] == "1", c.log = a["--registro-imagenes"], c.window = windowed;
            if (const auto v = split(a["--imagenes"], ':'); v.size() >= 3) c.first = std::stoull(v[0]), c.last = std::stoull(v[1]), c.images = a["--imagenes"].substr(v[0].size() + v[1].size() + 2);
            cadence = std::make_unique<cadence::Cadence>(*host, c);
            cadence->start();
        }
    }
    const auto skip = [&, from = trace_from](std::uint64_t now) {
        if (!a["--sin-dibujo"].empty()) ps2::gs::skip_primitives() = (!frames || now % frames < frames - kLead) && (!from || now + kLead < from);
    };
    std::unique_ptr<audio::EchoStream> echo;
    std::unique_ptr<audio::Device> device;
    if (a["--sonido"] == "1") echo = std::make_unique<audio::EchoStream>(), device = std::make_unique<audio::Device>(*echo, a["--volumen"].empty() ? 0.0f : std::stof(a["--volumen"]) / 100);
    constexpr auto kField = std::chrono::milliseconds(20);
    auto due = std::chrono::steady_clock::time_point{};
    std::uint64_t late = 0;
    double worst_ms = 0;
    auto last = std::chrono::steady_clock::now();
    o.on_vblank = [&] {
        if (echo) {
            const auto t = std::chrono::steady_clock::now();
            due = due == std::chrono::steady_clock::time_point{} ? t : due + kField;
            if (t > due) {
                ++late, worst_ms = std::max(worst_ms, std::chrono::duration<double, std::milli>(t - due).count());
                std::fprintf(stderr, "tarde campo=%llu ms=%.1f\n", static_cast<unsigned long long>(ps2::frame_count()), std::chrono::duration<double, std::milli>(t - due).count());
                if (t > due + 3 * kField) due = t;
            }
            util::sleep_until_ns(util::now_ns() + static_cast<std::uint64_t>(std::max<std::int64_t>(0, std::chrono::duration_cast<std::chrono::nanoseconds>(due - std::chrono::steady_clock::now()).count() - 1000000)));
            while (std::chrono::steady_clock::now() < due) std::this_thread::yield();
            const auto slot = static_cast<std::uint64_t>(static_cast<std::int64_t>(util::now_ns()) + std::chrono::duration_cast<std::chrono::nanoseconds>(due - std::chrono::steady_clock::now()).count());
            if (cadence) cadence->pace(ps2::frame_count(), slot);
            if (shown.is_open()) field_times.emplace_back(ps2::frame_count(), util::now_ns());
        }
        if (windowed) {
            if (window.close_requested()) ps2::halt("ventana cerrada");
            const auto p = window.pad();
            if (pad.empty()) {
                ps2::set_pad_buttons(p.buttons);
                for (int i = 0; const auto v : {p.right_x, p.right_y, p.left_x, p.left_y}) ps2::set_pad_axis(i++, v);
            }
        }
        const auto now = ps2::frame_count();
        const auto t = std::chrono::steady_clock::now();
        if (times.is_open()) {
            times << now << " " << std::chrono::duration<double, std::milli>(t - last).count();
            for (int i = 0; i < static_cast<int>(ps2::Subsystem::count); ++i) times << " " << ps2::subsystem_ms(static_cast<ps2::Subsystem>(i));
            if (host) {
                const auto c = host->counters();
                times << " " << c.gs_ms << " " << c.present_ms << " " << c.gpu_ms << " " << c.gpu_wait_ms << " " << ps2::thread_waited_ms(0) << " " << ps2::thread_waited_ms(1) << " " << ps2::vu_thread_idle_ms() << " " << c.readback_pixels << " " << c.texture_bytes;
            }
            times << "\n";
        }
        if (now <= forced_until)
        for (const auto &[where, value] : forced)
            if (auto *at = where.resolve()) *reinterpret_cast<std::uint32_t *>(at) = value;
        if (!a["--whack"].empty()) {
            if (!whack) whack.emplace(std::span(ps2::g_ram, ps2::kRamSize), cpu != "interprete");
            if (whack->playing())
                for (const auto &w : std::exchange(whack_orders, {}))
                    if (const auto why = whack->apply(whack::parse_order(w))) whack_errors.push_back(*why);
            whack->tick();
        }
        if (probe.is_open()) {
            probe << now << std::hex;
            for (const auto &w : probed) {
                const auto *at = w.resolve();
                probe << ' ' << (at ? *reinterpret_cast<const std::uint32_t *>(at) : 0u);
            }
            probe << std::dec << '\n';
        }
        if (dumps.contains(now)) std::ofstream(dump_prefix + std::to_string(now) + ".ram", std::ios::binary).write(reinterpret_cast<const char *>(ps2::g_ram), ps2::kRamSize);
        if (host && !host->failure().empty()) ps2::halt(host->failure());
        if (host && a["--hilos"] != "1") (void)ps2::post_present(windowed && cadence ? 6 : 2);
        last = t;
        if (recorder && recorder->finished()) ps2::halt("traza completa");
        // Sin dibujar se avanza deprisa; la memoria del GS deja de ser la real.
        skip(now);
        if (const auto it = pad.find(now); it != pad.end()) ps2::set_pad_buttons(static_cast<std::uint16_t>(it->second));
        const bool hash = trace.first && now % trace.first == 0, save = keep.first && now == keep.first;
        if (hash || save) ps2::request_checkpoint([&, hash, save] {
            if (hash) hashes << session::section_hashes() << std::endl;
            if (save) std::printf("guardado=%d\n", ps2::save_state(keep.second));
        });
    };
    // Lo que genera la SPU2, y qué se lee del disco y cuándo: con eso se sabe qué pista tenía que sonar (tools/audio).
    audio::WavWriter<std::int16_t> wav(util::from_utf8(a["--audio"]));
    std::ofstream reads(a["--lecturas"]);
    std::uint64_t samples = 0;
    if (!a["--audio"].empty() || reads.is_open() || echo) ps2::set_audio_sink([&](const std::int16_t *s, std::size_t n) {
        wav.add(s, n), samples += n;
        if (echo) echo->push(s, n);
    });
    if (reads.is_open()) o.on_disc_read = [&](std::uint32_t sector, std::uint32_t count) { reads << samples << " " << sector << " " << count << "\n"; };
    std::uint32_t entry = 0;
    const auto finished = [&] { return !recorder || (recorder->finished() && !recorder->failed()); };
    if (!ps2::load_elf(a["--elf"], entry)) throw std::runtime_error("ejecutable ilegible");
    ps2::boot(entry, {"SLES_539.74"});
    if (!a["--estado"].empty()) {
        auto state = util::read_file(util::from_utf8(a["--estado"]), 1u << 30);
        save::Info info;
        if (a["--estado"].ends_with(".alcsave")) state = save::unpack(state, info);
        if (!ps2::load_state(state.data(), state.size())) throw std::runtime_error("el estado no carga");
    }
    const auto start = std::chrono::steady_clock::now();
    const auto first = ps2::frame_count();
    const std::string watch = a["--vigilar"], watch_file = watch.substr(watch.find(':') + 1);
    if (!watch.empty()) {
        std::vector<std::uint32_t> at;
        for (const auto &w : split(watch.substr(0, watch.find(':')), ',')) at.push_back(static_cast<std::uint32_t>(std::stoul(w, nullptr, 16)));
        lab::Watch::start(at);
    }
    skip(first);  // también el campo a medias del estado cargado
    ps2::run();
    if (!watch.empty()) {
        lab::Watch::stop();
        std::ofstream out(watch_file);
        for (const auto &[k, h] : lab::Watch::hits) out << std::hex << std::get<0>(k) << " pc=" << std::get<1>(k) << " ra=" << std::get<2>(k) << std::dec << " veces=" << h.count << std::hex << " ultimo=" << h.before << "->" << h.after << "\n";
    }
    if (echo) {
        const auto e = echo->stats();
        const auto d = device->stats();
        std::printf("sonido campos=%llu tarde=%llu peor_retraso_ms=%.1f vacios=%llu silencio_ms=%.1f recortes=%llu tarjeta_sin_datos=%llu dispositivo=%d\n", static_cast<unsigned long long>(ps2::frame_count() - first), static_cast<unsigned long long>(late), worst_ms,
                    static_cast<unsigned long long>(e.underruns), static_cast<double>(e.silent) / 48, static_cast<unsigned long long>(e.skips), static_cast<unsigned long long>(d.late), d.device.empty() ? 0 : 1);
        device.reset();
    }
    if (whack) std::printf("%s", whack::report(*whack, "", whack_errors, {}).c_str());
    const std::string hashes_at_end = session::section_hashes();
    if (cadence) {
        cadence->stop();
        host->stop();
        const auto c = cadence->stats();
        const auto n = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
        std::printf("cadencia escenas=%llu imagenes=%llu dibujadas=%llu sin_movimiento=%llu originales=%llu ahorradas=%llu a_destiempo=%llu distintas=%llu repetidas=%llu cortes_de_plano=%llu matrices=%llu emparejadas=%llu movidas=%llu quietas_por_salto=%llu mezclados=%llu emparejar_ms=%.3f peor_ms=%.2f mezclar_ms=%.3f\n",
                    n(c.scenes), n(c.images), n(c.drawn), n(c.still), n(c.original), n(c.spared), n(c.settled), n(c.distinct), n(c.repeated), n(c.cuts), n(c.matrices), n(c.matched), n(c.moved), n(c.held), n(c.mixed),
                    c.scenes ? c.match_ms / static_cast<double>(c.scenes) : 0, c.worst_match_ms, c.drawn ? c.blend_ms / static_cast<double>(c.drawn) : 0);
        if (auto g = c.gaps, d = c.margins; !g.empty()) {
            std::sort(g.begin(), g.end()), std::sort(d.begin(), d.end());
            const auto q = [](const std::vector<float> &v, double p) { return static_cast<double>(v[static_cast<std::size_t>(p * static_cast<double>(v.size() - 1))]); };
            std::printf("ventana presentadas=%llu renunciadas_vu=%llu renunciadas_gs=%llu tarde=%llu peor_ms=%.1f margen_ms p50=%.2f p95=%.2f separacion_ms p1=%.2f p50=%.2f p99=%.2f max=%.2f\n", n(c.shown), n(c.dropped_vu), n(c.dropped_render), n(c.late), c.worst_late_ms,
                        q(d, .5), q(d, .95), q(g, .01), q(g, .5), q(g, .99), q(g, 1));
        }
    } else if (host) host->stop();
    finished_run = true;
    for (const auto &[field, ns] : field_times) shown << "campo " << ns << ' ' << field << '\n';
    ps2::gs::set_observer(nullptr, false);
    ps2::set_audio_sink({});
    const auto use = ps2::audio_use();
    std::printf("voces_iniciadas=%llu musica_s=%.1f cortes_del_juego=%llu ruido=%llu modulacion=%llu barridos=%llu\n", static_cast<unsigned long long>(use.key_ons), static_cast<double>(use.streamed) / 48000, static_cast<unsigned long long>(use.starved),
                static_cast<unsigned long long>(use.noise), static_cast<unsigned long long>(use.pitch_modulation), static_cast<unsigned long long>(use.sweeps));
    if (!finished()) throw std::runtime_error("la traza no se ha completado");
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::printf("motor=%s vblank=%llu ms=%.0f ms_por_vblank=%.3f parada=\"%s\" vu1_traducidas=%llu vu1_interpretadas=%llu\n%s\n", cpu.c_str(), static_cast<unsigned long long>(ps2::frame_count()), ms,
                ms / static_cast<double>(ps2::frame_count() - first), ps2::halt_reason().c_str(),
                static_cast<unsigned long long>(ps2::vu1_compiled_calls()), static_cast<unsigned long long>(ps2::vu1_interpreted_calls()), hashes_at_end.c_str());
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr, "error: %s\n", e.what());
    return 1;
}
