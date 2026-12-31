// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "util/sleep.hpp"
#include "gfx/gs_host.hpp"
#include "clock/relojes.hpp"
#include "gfx/window.hpp"
#include "text/kazing_text.hpp"
#include "trace/gs_trace.hpp"
#include "util/files.hpp"
#include "zing/player.hpp"

#include "coregs/coregs.h"
#include "gs/gif.hpp"
#include "gs/gs.hpp"
#include "ps2/system.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>

namespace alchemy::gfx {
namespace {
using Steady = std::chrono::steady_clock;
std::uint64_t nanos() { return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Steady::now().time_since_epoch()).count()); }
double since(Steady::time_point t) { return std::chrono::duration<double, std::milli>(Steady::now() - t).count(); }
void add(std::atomic<double> &to, double v) { to.store(to.load(std::memory_order_relaxed) + v, std::memory_order_relaxed); }  // un solo hilo escribe

constexpr clock::Rate kDisplay{60, 1};  // salida a 60 Hz; la simulación sigue en 50 campos
constexpr char kStateMagic[8] = {'A', 'L', 'C', 'G', 'S', '0', '0', '1'};

// Lo que ya esté en el entorno manda: es para diagnóstico. Lo que puso otro anfitrión de este proceso, no: los ajustes pueden cambiar en marcha.
// Vacío, se quita. Solo la llama el hilo que abre los gráficos.
void setting(const char *name, const std::string &value) {
    static std::set<std::string> ours;
    if (std::getenv(name) && !ours.contains(name)) return;
    ours.insert(name);
#ifdef _WIN32
    // En Unicode: IronGS lee así las rutas, y una carpeta con ñ acabaría en otra de nombre estropeado.
    _wputenv_s(util::from_utf8(name).c_str(), util::from_utf8(value).c_str());
#else
    value.empty() ? unsetenv(name) : setenv(name, value.c_str(), 1);
#endif
}
}

GsHost::GsHost(const launch::Graphics &options, Window *window) : options_(options), window_(window), wide_(options.wide) {}
GsHost::~GsHost() { stop(); }

bool GsHost::start(std::string &error) {
    if (const char *v = std::getenv("ALCHEMY_PRUEBA_FALLO_GPU")) fail_at_ = std::strtoull(v, nullptr, 10);
    // Pruebas del cambio en marcha: una API que no arranca, o ninguna después de la primera vez.
    if (const std::string v = std::getenv("ALCHEMY_PRUEBA_SIN_API") ? std::getenv("ALCHEMY_PRUEBA_SIN_API") : ""; !v.empty()) {
        static int started = 0;
        const auto name = options_.api == launch::GpuApi::vulkan ? "vulkan" : options_.api == launch::GpuApi::d3d12 ? "d3d12" : options_.api == launch::GpuApi::d3d11 ? "d3d11" : "auto";
        if (v == name || (v == "todas" && started++)) return error = "prueba: no arranca", false;
    }
    setting("COREGS_HW_CORE", "2");
    // Certificado en M1b: las texturas que caen sobre bufferes dibujados se mezclan en la GPU, sin bajar los bufferes.
    setting("COREGS_CORE2_WHOLE_BLOCK_WRITES", "1");
    using launch::Filter;
    setting("COREGS_CORE2_PRESENT_FILTER", options_.filter == Filter::bilinear ? "bilinear" : options_.filter == Filter::lanczos ? "lanczos" : "fsr1");
    setting("COREGS_HW_API", options_.api == launch::GpuApi::automatic ? "" : options_.api == launch::GpuApi::vulkan ? "vulkan" : options_.api == launch::GpuApi::d3d12 ? "d3d12" : "d3d11");
    setting("COREGS_PRESENT_MODE", options_.vsync ? "" : "immediate");
    setting("COREGS_HW_ADAPTER", options_.adapter);
    if (!options_.shader_cache.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(options_.shader_cache, ec);
        if (!ec) setting("COREGS_HW_SHADER_CACHE", util::to_utf8(options_.shader_cache));
    }
    if (skip_) setting("COREGS_HW_SHADER_PREPARE", "session");
    if (options_.threads > 1) ps2::start_render_thread();
    if (options_.threads > 2) ps2::start_vu_thread();
    if (options_.threads < 2) {  // todo en el hilo que emula: solo para comparar
        if (!open(error)) return false;
        ps2::gs::set_observer(this, true);
        return true;
    }
    render_ = std::thread([this] { render_loop(); });
    ready_.wait(0);
    if (ready_.load() < 0) return error = error_, stop(), false;
    ps2::gs::set_observer(this, true);
    if (options_.threads > 2) vu_ = std::thread([] { ps2::run_vu_thread(); });
    return true;
}

bool GsHost::open(std::string &error) {
    renderer_ = std::make_unique<coregs::Renderer>();
    if (options_.hd_text) {
        if (const char *other = std::getenv("ALCHEMY_TEXTOS_FUENTE")) {  // para comparar fuentes
            std::ifstream f(util::from_utf8(other), std::ios::binary);
            font_.assign(std::istreambuf_iterator<char>(f), {});
            text_ = std::make_unique<text::KazingText>(font_);
        } else text_ = std::make_unique<text::KazingText>();
        renderer_->set_sprite_overlay(text_.get());
    }
    coregs::Options o;
    try {
        o = coregs::parse_options([](const char *name) -> const char * { return std::getenv(name); });
    } catch (const std::exception &e) { return error = e.what(), false; }
    const std::uint32_t quarters = std::clamp<std::uint32_t>(options_.scale_quarters, 4, 12);  // de x1 a x3 (D57)
    o.scale = (quarters + 3) / 4, o.scale_quarters = quarters % 4 ? quarters : 0;
    o.gpu_timing = true;
    if (skip_) {  // la primera sesión de una instalación también sabe qué preparar
        static constexpr std::uint32_t known[] = {
#include "estados_graficos.inc"
        };
        static_assert(std::size(known) % coregs::GameProfile::kShaderVariantWords == 0);
        coregs::GameProfile p = renderer_->profile();
        p.known_shader_variants = known, p.known_shader_variant_words = std::size(known);
        renderer_->set_profile(p);
    }
    if (!renderer_->init(o, error)) return false;
    api_ = renderer_->device_report().api, device_ = renderer_->device_report().device_name;
    if (window_) {
        width_ = window_->width(), height_ = window_->height();
        if (!renderer_->attach_window(window_->handle(), width_, height_, error)) return false;
        shown_wide_ = wide_.load();
        renderer_->set_display_aspect(true, shown_wide_ ? 1777778u : 1333333u);
    }
    // Que no se puedan preparar no impide jugar: el motor los hace sobre la marcha.
    if (std::string why; skip_ && !renderer_->ready_shaders(progress_, *skip_, why)) std::fprintf(stderr, "[shaders] sin preparar: %s\n", why.c_str());
    return true;
}

void GsHost::fail(std::string why) {
    if (failed_.load()) return;
    error_ = std::move(why), failed_ = true;
}

void GsHost::check_gpu() {
    if (const std::string why = renderer_->failure(); !why.empty()) fail("la GPU ha fallado: " + why);
    if (failed_.load()) throw std::runtime_error(error_);
}

std::string GsHost::text_report() const {
    return text_ && renderer_ ? "hojas=" + std::to_string(text_->sheets()) + " cache=" + std::to_string(text_->cached_bytes()) + " " + renderer_->overlay_report() : std::string();
}

void GsHost::finish() {
    if (render_.joinable()) stop_ = true, ps2::wake_render_thread(), render_.join();
}

void GsHost::stop() {
    if (vu_.joinable()) ps2::stop_vu_thread(), vu_.join();
    finish();
    if (ps2::gs::observer() == this) ps2::gs::set_observer(nullptr, false);
    renderer_.reset();
}

void GsHost::render_loop() {
    std::string error;
    if (!open(error)) {
        error_ = error, renderer_.reset(), ready_ = -1;
        ready_.notify_all();
        return;
    }
    ready_ = 1;
    ready_.notify_all();
    const bool own_clock = window_ && options_.experience == launch::Experience::original;  // en Modo PC presenta la cadencia
    clock::SimulationClock display(kDisplay, 1);  // si se retrasa no recupera presentaciones: no tendría sentido
    display.start(nanos());
    while (!stop_.load()) {
        const std::uint64_t now = nanos(), next = display.next();
        if (next <= now) {
            display.take(now);
            if (own_clock || (window_ && !later_ && repeat_.load(std::memory_order_relaxed))) show();
            continue;
        }
        if (later_ && now >= later_ns_) {
            show_later();
            continue;
        }
        if (wanted_.load()) take();
        const std::uint64_t until = later_ ? std::min(next, later_ns_) : next;
        const double budget = static_cast<double>(until - now) / 1e6;
        const auto t = Steady::now();
        const auto r = ps2::render_pending(false, nullptr, nullptr, std::min(budget, 4.0));
        if (r != ps2::Rendered::idle) add(gs_ms_, since(t));
        else {
            add(gs_ms_, since(t));
            if (stop_.load()) continue;
            // Cerca del instante de una imagen se espera con reloj fino: la espera por trabajo solo entiende de milisegundos.
            if (later_ && budget < 3) util::sleep_until_ns(std::min(until, now + 200'000));
            else ps2::wait_render_work(std::max(1, static_cast<int>(budget) - (later_ ? 2 : 0)));
        }
    }
    if (window_) renderer_->detach_window();
    renderer_->wait_idle();
    if (std::getenv("ALCHEMY_TEXTOS_INFORME") && text_) std::fprintf(stderr, "[kazing text] %s\n", text_report().c_str());
    renderer_.reset();
}

// Una oportunidad de presentación: la última imagen compuesta, nueva o repetida.
void GsHost::adapt() {
    if (window_->width() != width_ || window_->height() != height_) {
        width_ = window_->width(), height_ = window_->height();
        if (width_ && height_) renderer_->resize_window(width_, height_);
    }
    if (const bool wide = wide_.load(); wide != shown_wide_) shown_wide_ = wide, renderer_->set_display_aspect(true, wide ? 1777778u : 1333333u);
    if (player_ && width_ && height_ && !options_.frames_every) {  // al volcar imágenes, enteras
        const double aspect = shown_wide_ ? 16.0 / 9 : 4.0 / 3, w = std::min<double>(width_, height_ * aspect);
        player_->display(static_cast<int>(std::lround(w)), static_cast<int>(std::lround(w / aspect)));
    }
}

// ZING. La imagen del GS dice qué cinemática y qué imagen es; la restaurada solo cambia lo que se ve.
bool GsHost::track(double field) {
    if (!player_ || !player_->watching()) return movie_ = false;
    coregs::ScanoutRequest shot;
    shot.native = true;
    return movie_ = renderer_->scanout(shot) && player_->track(shot.pixels.data(), shot.width, shot.height, field);
}

bool GsHost::give(double field) {
    int w = 0, h = 0;
    const std::uint32_t *picture = player_->picture(field, w, h);
    if (picture) renderer_->set_picture(picture, static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h));
    given_ = picture, given_w_ = static_cast<std::uint32_t>(w), given_h_ = static_cast<std::uint32_t>(h);
    return picture;
}

void GsHost::show() {
    const auto t = Steady::now();
    adapt();
    if (!width_ || !height_) return;  // minimizada
    // A 60 imágenes por segundo, cada presentación lleva la de su instante y no la del último campo.
    if (movie_ && player_->fps() == 60 && render_.joinable()) {
        const double field = (static_cast<double>(nanos()) - field_ns_) / 2e7;
        gap_ = !give(field);
        if (!gap_ && !player_->repeated() && renderer_->end_frame(coregs::PresentPhase::progressive)) fresh_ = true;
        renderer_->set_picture(nullptr, 0, 0);
    }
    renderer_->present_slot();
    if (shown_ && fresh_) shown_(nanos(), ready_id_);
    presents_.fetch_add(1), repeats_.fetch_add(fresh_ ? 0 : 1);
    fresh_ = false;
    add(present_ms_, since(t));
}

bool GsHost::compose(double field) {
    if (!window_) return false;
    const auto t = Steady::now();
    adapt();
    if (field >= 0 && width_ && height_ && track(field)) give(field);
    const bool ready = width_ && height_ && renderer_->end_frame(coregs::PresentPhase::progressive);
    add(present_ms_, since(t));
    return ready;
}

void GsHost::show_image(std::uint64_t id) {
    const auto t = Steady::now();
    renderer_->present_slot();
    if (shown_) shown_(nanos(), id);
    presents_.fetch_add(1);
    add(present_ms_, since(t));
}

void GsHost::gif(int path, const std::uint8_t *data, std::size_t bytes) {
    if (!renderer_->gif_transfer(path, data, bytes)) fail("AlchemyGS rechaza un paquete GIF");
}

void GsHost::privileged(std::uint32_t address, std::uint64_t value) {
    address &= ~7u;
    if (address >= 0x12001000u) {
        // CSR y compañía los lleva el runtime. Solo interesa el reinicio del GS.
        if (address == 0x12001000u && (value & 0x200u)) renderer_->reset_context(), renderer_->reset_gif_paths();
        return;
    }
    renderer_->write_privileged(address, value);
}

void GsHost::set_crt(std::uint32_t interlace, std::uint32_t mode, std::uint32_t field) {
    for (const auto &[address, value] : trace::crt_registers(interlace, mode, field)) renderer_->write_privileged(address, value);
}

void GsHost::vblank(bool odd_field) {
    if (fail_at_ && ps2::gs::observed_frame() >= fail_at_) renderer_->inject_failure();
    if (const std::string why = renderer_->failure(); !why.empty()) return fail("la GPU ha fallado: " + why);
    renderer_->set_display_field(!odd_field);  // el campo que se estaba mostrando, no el que empieza
    const std::uint64_t frame = ps2::gs::observed_frame();
    if (window_ && options_.experience == launch::Experience::original) {
        // El juego dibuja las líneas completas y la consola las parte en campos (docs/VENTANA.md): se compone la imagen entera.
        const auto t = Steady::now();
        const double now = static_cast<double>(nanos()) - static_cast<double>(frame) * 2e7;
        field_ns_ = std::abs(now - field_ns_) > 1e8 ? now : field_ns_ + (now - field_ns_) * 0.02;
        bool done = false;
        if (!track(static_cast<double>(frame))) gap_ = true;
        else if (player_->fps() == 60 && render_.joinable()) done = !gap_;  // la pone show(), cada una en su instante
        else done = give(static_cast<double>(frame)) && player_->repeated();
        if (done) renderer_->set_picture(nullptr, 0, 0);
        else if (renderer_->end_frame(coregs::PresentPhase::progressive)) fresh_ = true, ready_id_ = frame;
        add(present_ms_, since(t));
    }
    if (options_.frames_every && frame % options_.frames_every == 0) capture_image(frame);
    renderer_->flush();
    renderer_->next_frame();
    const auto c = renderer_->render_counters();
    gpu_ms_ = static_cast<double>(c.gpu_busy_ns) / 1e6, gpu_wait_ms_ = static_cast<double>(c.gpu_fence_wait_ns) / 1e6;
    readback_ = c.writeback_pixels, textures_ = c.texels;
    fields_.fetch_add(1);
    if (window_ && !render_.joinable()) show();  // sin hilo propio no hay reloj de 60 Hz: solo para comparar
}

bool GsHost::read_image(std::uint8_t *data, std::uint32_t qwords) {
    renderer_->read_transfer_fifo(data, static_cast<std::size_t>(qwords) * 16);
    return true;
}

void GsHost::memory(std::uint8_t *out) {
    // A mitad de un paquete no se puede capturar: la sesión lo intenta de nuevo en el campo siguiente.
    for (int path = 1; path <= 3; ++path)
        if (renderer_->gif_busy(path)) throw std::runtime_error("el GS esta a mitad de un paquete");
    const std::uint8_t *m = renderer_->map_vram(0, ps2::gs::kMemorySize);
    if (!m) throw std::runtime_error("AlchemyGS no entrega su memoria");
    check_gpu();  // bajar la memoria tambien puede fallar
    std::memcpy(out, m, ps2::gs::kMemorySize);
}

// La memoria va siempre a su tamaño nativo: el estado no depende de la escala, de la API ni de la tarjeta gráfica.
void GsHost::save(std::vector<std::uint8_t> &out) {
    const auto state = renderer_->save_state();
    check_gpu();
    if (state.empty()) throw std::runtime_error("AlchemyGS no entrega su estado");
    out.assign(kStateMagic, kStateMagic + sizeof kStateMagic);
    out.insert(out.end(), state.begin(), state.end());
}

void GsHost::load(const std::vector<std::uint8_t> &data) {
    const bool own = data.size() > sizeof kStateMagic && !std::memcmp(data.data(), kStateMagic, sizeof kStateMagic);
    if (own) {
        if (!renderer_->load_state(data.data() + sizeof kStateMagic, data.size() - sizeof kStateMagic)) throw std::runtime_error("el estado del GS no es de esta version");
        return;
    }
    // Estado hecho con el rasterizador de software (solo el laboratorio los mezcla): se rehace desde el GS del runtime.
    renderer_->reset_context(), renderer_->reset_gif_paths(), renderer_->clear_vram();
    const auto regs = ps2::gs::display_regs();
    set_crt(1, 3, 0);
    for (const auto &[address, value] : {std::pair{0x12000000u, regs.pmode}, {0x12000020u, regs.smode2}, {0x12000070u, regs.dispfb[0]}, {0x12000080u, regs.display[0]}, {0x12000090u, regs.dispfb[1]}, {0x120000A0u, regs.display[1]}})
        renderer_->write_privileged(address, value);
    const auto q = trace::gs_snapshot();
    renderer_->gif_transfer(3, reinterpret_cast<const std::uint8_t *>(q.data()), q.size() * 8);
}

void GsHost::take() {
    coregs::ScanoutRequest r;
    std::lock_guard g(picture_lock_);
    if (movie_ && given_) picture_.width = static_cast<int>(given_w_), picture_.height = static_cast<int>(given_h_), picture_.pixels.assign(given_, given_ + std::size_t{given_w_} * given_h_);
    else if (renderer_->scanout(r)) picture_ = {static_cast<int>(r.width), static_cast<int>(r.height), std::move(r.pixels)};
    wanted_ = false, picture_ready_.notify_all();
}

Picture GsHost::picture() {
    if (!render_.joinable()) return {};
    std::unique_lock g(picture_lock_);
    picture_ = {}, wanted_ = true;
    ps2::wake_render_thread();
    picture_ready_.wait_for(g, std::chrono::seconds(1), [this] { return !wanted_.load(); });
    return std::exchange(picture_, {});
}

void GsHost::capture_image(std::uint64_t frame) {
    coregs::ScanoutRequest r;
    if (movie_ && given_) r.width = given_w_, r.height = given_h_, r.pixels.assign(given_, given_ + std::size_t{given_w_} * given_h_);  // lo que se ve
    else if (!renderer_->scanout(r)) return;
    char name[40];
    std::snprintf(name, sizeof name, "%08llu.ppm", static_cast<unsigned long long>(frame));
    std::ofstream f(options_.frames / name, std::ios::binary);
    f << "P6\n" << r.width << " " << r.height << "\n255\n";
    std::vector<char> rgb(r.pixels.size() * 3);
    for (std::size_t i = 0; i < r.pixels.size(); ++i)
        for (int c = 0; c < 3; ++c) rgb[i * 3 + static_cast<std::size_t>(c)] = static_cast<char>(r.pixels[i] >> (8 * c));
    f.write(rgb.data(), static_cast<std::streamsize>(rgb.size()));
}

Counters GsHost::counters() const {
    return {gs_ms_.load(), present_ms_.load(), gpu_ms_.load(), gpu_wait_ms_.load(), readback_.load(), textures_.load(), fields_.load(), presents_.load(), repeats_.load()};
}

}
