// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "cadence.hpp"

#include "coregs/coregs.h"
#include "util/sleep.hpp"
#include "gs/gif.hpp"
#include "gs/queue.hpp"
#include "ps2/memory.hpp"
#include "ps2/system.hpp"

#include "hw.hpp"
#include "vif.hpp"
#include "vu_micro.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace alchemy::cadence {
namespace {

using namespace ps2::gs;
constexpr std::uint32_t kMark = 0xD8600000u;  // no es una dirección del GS: órdenes del hilo del VU1 al de render, en su orden
enum Flag : std::uint32_t { kMade = 8, kBegin = 16, kUnmeasured = 32 };
constexpr double kMaxMargin = 20, kSpareMargin = 0.7;  // ms
constexpr std::size_t kSceneWords = 4096;
double since(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); }

// Lo que el VU1 y el VIF1 recuerdan de un envío a otro. Repetir una imagen no debe dejar rastro en la siguiente.
struct VuState {
    ps2::Vu0Regs regs;
    std::array<std::uint8_t, 16384> data, code;
    std::array<std::uint32_t, 8> fill;
    std::uint32_t cycle, mode, mask, itops, base, ofst, mark;

    void save() {
        regs = ps2::vu::regs(1);
        std::memcpy(data.data(), ps2::g_vu1_mem, data.size()), std::memcpy(code.data(), ps2::g_vu1_code, code.size());
        const auto r = [](std::uint32_t reg) { return ps2::vif::read(1, reg); };
        for (std::uint32_t i = 0; i < 4; ++i) fill[i] = r(0x100 + i * 16), fill[4 + i] = r(0x140 + i * 16);
        mark = r(0x30), cycle = r(0x40), mode = r(0x50), mask = r(0x70), itops = r(0x90), base = r(0xA0), ofst = r(0xB0);
    }
    void restore() const {
        ps2::vu::regs(1) = regs;
        std::memcpy(ps2::g_vu1_mem, data.data(), data.size());
        if (std::memcmp(ps2::g_vu1_code, code.data(), code.size())) std::memcpy(ps2::g_vu1_code, code.data(), code.size()), ps2::vu::code_changed(1);
        const std::uint32_t w[] = {0x01000000u | (cycle & 0xFFFF), 0x05000000u | mode, 0x20000000u, mask, 0x30000000u, fill[0], fill[1], fill[2], fill[3], 0x31000000u, fill[4], fill[5], fill[6], fill[7],
                                   0x04000000u | itops, 0x03000000u | base, 0x02000000u | ofst, 0x07000000u | (mark & 0xFFFF), 0, 0};
        ps2::vif::transfer(1, reinterpret_cast<const std::uint8_t *>(w), sizeof w / 16);
    }
};
static_assert(sizeof(std::uint32_t) * 20 % 16 == 0);

void send(const std::vector<std::uint32_t> &words) { ps2::vif::transfer(1, reinterpret_cast<const std::uint8_t *>(words.data()), static_cast<std::uint32_t>(words.size() / 4)); }

}

Cadence::Cadence(gfx::GsHost &host, const Options &options) : host_(host), options_(options) {
    if (!options.log.empty()) log_.open(options.log), image_log_.open(options.log + ".img");
    if (!options.images.empty()) std::filesystem::create_directories(options.images);
}
Cadence::~Cadence() { stop(); }

void Cadence::start() {
    ps2::start_vu_thread();
    set_observer(this, true);
    vu_ = std::thread([this] { vu_loop(); });
}

void Cadence::stop() {
    if (!vu_.joinable()) return;
    ps2::stop_vu_thread(), vu_.join();
    host_.finish();  // el hilo de render deja de usar este objeto antes de que desaparezca
    stats_.margin_ms = margin_ms_.load();
    if (observer() == this) set_observer(&host_, true);
}

void Cadence::pace(std::uint64_t field, std::uint64_t due_ns) {
    if (!favoured_) favoured_ = true, util::favour_this_thread();  // con pocos núcleos, las imágenes de más no le quitan el suyo al juego
    zero_ns_.store(static_cast<std::int64_t>(due_ns) - static_cast<std::int64_t>(field * 20'000'000), std::memory_order_relaxed);
}

void Cadence::vu_loop() {
    queue::vu_renders() = false;
    queue::role() = queue::Role::Vu;
    auto &in = queue::vu();
    for (;;) {
        queue::Header h;
        const std::uint8_t *payload = nullptr;
        while (in.peek(h, payload)) {
            if (h.type == queue::kStop) {
                settle();
                in.pop(h);
                return;
            }
            if (h.type == queue::kVuFence) {
                // Alguien necesita la máquina como la dejó el juego. La valla solo la baja el bucle original; el hilo que emula espera,
                // así que aquí se puede escribir en su cola.
                hurry();
                settle();
                if (!group_.empty()) ++stats_.mixed, broken_ = true, replay();
                in.post(queue::kStop, 0, 0, nullptr, 0);
                ps2::run_vu_thread(false);
                queue::role() = queue::Role::Vu;
                continue;
            }
            handle({h.type, h.arg0, h.arg1, {payload, payload + h.bytes}});
            in.pop(h);
        }
        in.wait_for_work(50);
    }
}

void Cadence::handle(const Message &m) {
    const auto bytes = static_cast<std::uint32_t>(m.data.size());
    const auto forward = [&] { queue::render().post(static_cast<queue::Type>(m.type), m.arg0, m.arg1, m.data.data(), bytes); };
    switch (m.type) {
    case queue::kVif1: group_.push_back(m); return;
    case queue::kPath3Idle: return chain_done();
    case queue::kPresent: return forward();  // solo mide cuánto va por detrás el render: no espera a nada
    case queue::kVblank: {
        std::uint64_t now;
        std::memcpy(&now, m.data.data(), sizeof now);
        forward();
        show_.clear();
        return field(now);
    }
    default: break;
    }
    const bool simple = m.type == queue::kGif || m.type == queue::kVif1Write || m.type == queue::kPrivileged || m.type == queue::kSetCrt;
    if (m.type == queue::kGif && m.arg0 == 3) show_.push_back(m);
    if (owed_ && simple && group_.empty()) return deferred_.push_back(m);
    if (!simple) hurry();
    settle();  // lee del GS o lo reinicia: tiene que encontrarlo como lo dejaría el juego
    if (!group_.empty()) ++stats_.mixed, broken_ = true, replay();
    switch (m.type) {
    case queue::kVif1Write: return ps2::vif::write(1, m.arg0, m.arg1);
    case queue::kGif: return ps2::gif::transfer(static_cast<int>(m.arg0), m.data.data(), m.arg1);
    case queue::kGifReset: ps2::gif::drop_held(); return forward();
    case queue::kVuReset: forget(), ps2::vif::reset_vu_side(), ps2::vu::reset(); return;
    default: return forward();
    }
}

// El juego está parado esperando al render, para leer del GS o guardar: lo ya encargado se enseña sin aguardar a su instante.
void Cadence::hurry() { hurry_.store(next_, std::memory_order_relaxed); }

void Cadence::replay() {
    for (const auto &m : group_) ps2::vif::transfer(1, m.data.data(), m.arg0, m.arg1);
    group_.clear();
}

void Cadence::run_deferred() {
    owed_ = false;
    for (const auto &m : deferred_) {
        switch (m.type) {
        case queue::kVif1: ps2::vif::transfer(1, m.data.data(), m.arg0, m.arg1); break;
        case queue::kPath3Idle: ps2::gif::vif1_idle(); break;
        case queue::kVif1Write: ps2::vif::write(1, m.arg0, m.arg1); break;
        case queue::kGif: ps2::gif::transfer(static_cast<int>(m.arg0), m.data.data(), m.arg1); break;
        default: queue::render().post(static_cast<queue::Type>(m.type), m.arg0, m.arg1, m.data.data(), static_cast<std::uint32_t>(m.data.size())); break;
        }
    }
    deferred_.clear();
}

// Dibuja tal cual la imagen del juego que estaba pendiente y, detrás, todo lo que llegó después.
void Cadence::settle() {
    if (!owed_) return;
    ++stats_.settled;
    draw({}, 0);
    ps2::gif::vif1_idle();
    run_deferred();
}

void Cadence::draw(const Match &m, float t) {
    const auto start = std::chrono::steady_clock::now();
    blend(before_, after_, m, t, words_);
    stats_.blend_ms += since(start);
    send(words_);
}

// Si el equipo no da para todas, se renuncia a intermedias: el juego y el sonido no pueden esperar por la fluidez.
bool Cadence::worth_it(std::uint64_t number) const {
    if (!options_.window || !zero_ns_.load()) return true;
    if (urgent_.load(std::memory_order_relaxed)) return false;
    return static_cast<double>(static_cast<std::int64_t>(util::now_ns()) - instant_ns(number)) / 1e6 + cost_ms_.load() < kMaxMargin + 2;
}

void Cadence::mark(std::uint64_t number, std::uint32_t flags, float t) {
    queue::render().post(queue::kPrivileged, kMark | flags, 0, &number, sizeof number);
    if (log_.is_open() && !(flags & kBegin)) log_ << number << ' ' << now_ << ' ' << (flags & kMade ? 1 : 0) << ' ' << t << '\n';
}

// Empieza el campo `now`. Con una escena 3D en curso sus instantes los reparte la siguiente; sin ella, se enseña lo que haya.
void Cadence::field(std::uint64_t now) {
    const bool jump = now != now_ + 1;
    now_ = now;
    if (options_.verify) return;
    if (jump) {
        // Arranque o estado cargado: nada de lo anterior sirve.
        settle(), forget();
        flat_ = true, scene_end_ = now, next_ = (field_at(now) + 49) / 50;
    }
    std::uint32_t flags = 0;
    if (!flat_ && now > scene_end_) settle(), forget(), flat_ = true, flags = kUnmeasured;  // la escena prevista no llegó
    if (!flat_) return;
    for (; at(next_) < field_at(now); ++next_) mark(next_, kUnmeasured);
    for (; at(next_) < field_at(now + 1); ++next_) mark(next_, flags);
}

// Ha llegado entera una lista del juego. La imagen que lleva se enseñará dentro de `interval_` campos; hasta entonces la pantalla
// muestra la anterior, y ese hueco es el que se llena.
void Cadence::chain_done() {
    std::size_t words = 0;
    for (const auto &m : group_) words += m.arg0 * 4u - m.arg1;
    if (words < kSceneWords || broken_) {
        if (owed_ && !broken_) {
            deferred_.insert(deferred_.end(), std::make_move_iterator(group_.begin()), std::make_move_iterator(group_.end()));
            deferred_.push_back({queue::kPath3Idle, 0, 0, {}});
            group_.clear();
            return;
        }
        settle(), replay(), broken_ = false;
        return ps2::gif::vif1_idle();
    }
    after_.words.clear();
    for (const auto &m : group_) {
        const auto *w = reinterpret_cast<const std::uint32_t *>(m.data.data());
        after_.words.insert(after_.words.end(), w + m.arg1, w + m.arg0 * 4);
    }
    after_.parse();
    if (!after_.drawn()) {
        settle(), forget(), replay();
        return ps2::gif::vif1_idle();
    }
    ++stats_.scenes;
    if (kick_ && now_ - kick_ >= 1 && now_ - kick_ <= 2) interval_ = now_ - kick_;
    kick_ = now_, scene_end_ = now_ + interval_;
    if (options_.verify) return verify_scene();
    flat_ = false;
    Match m;
    if (have_before_ && options_.blend) {
        m = match(before_, after_);
        stats_.match_ms += m.ms, stats_.worst_match_ms = std::max(stats_.worst_match_ms, m.ms);
        stats_.matrices += m.matrices, stats_.matched += m.matched, stats_.moved += m.moved, stats_.held += m.held, stats_.cuts += m.cut;
    }
    const bool usable = options_.blend && have_before_ && !m.cut && !show_.empty();
    if (!usable) settle();
    static thread_local VuState saved;
    bool have_saved = false;
    for (; at(next_) < field_at(scene_end_); ++next_) {
        const std::uint64_t place = at(next_), from = field_at(kick_);
        const float t = place <= from ? 0.0f : static_cast<float>(place - from) / static_cast<float>(interval_ * options_.fps);
        if (owed_) {
            // La primera que se ve hace las veces de la imagen del juego: sube sus texturas y deja el GS listo para la siguiente.
            ++stats_.spared, ++stats_.drawn;
            mark(next_, kBegin | kUnmeasured);
            draw(m, t);
            ps2::gif::vif1_idle();
            run_deferred();
            mark(next_, kMade, t);
        } else if (!usable || t == 0 || m.pairs.empty()) {
            stats_.still += usable && t > 0;
            mark(next_, 0, usable ? t : -2);  // la imagen del juego ya es la de este instante
        } else if (!worth_it(next_)) {
            ++stats_.dropped_vu, ++troubles_;  // sigue en pantalla la que hubiera
        } else {
            if (!have_saved) saved.save(), have_saved = true;
            mark(next_, kBegin);
            draw(m, t);
            saved.restore();
            // El último paso del juego: copiar el búfer de trabajo al que se ve. Se repite con sus mismos paquetes.
            for (const auto &c : show_) ps2::gif::transfer(3, c.data.data(), c.arg1);
            mark(next_, kMade, t);
            ++stats_.drawn;
        }
    }
    settle();  // ningún instante cayó en este hueco, pero la siguiente necesita sus texturas
    std::swap(before_, after_);
    have_before_ = true;
    // Si la imagen nueva cae justo en un instante de pantalla se dibuja ya, que hay tiempo; si no, la dibujará su primera intermedia.
    owed_ = options_.blend && at(next_) != field_at(scene_end_);
    if (owed_) return group_.clear();
    replay();
    ps2::gif::vif1_idle();
}

// Laboratorio. Número par: la N-1 del juego, que acaba de copiarse a la pantalla. Impar: la misma, reconstruida. Con `redraw`, la lista
// de N-1 vuelta a dibujar en su propio instante: comprueba que la memoria gráfica sigue como la necesita.
void Cadence::verify_scene() {
    const Scene &from = options_.redraw ? before_ : older_;
    const float t = options_.redraw ? 0.0f : 0.5f;
    const Match far = have_older_ && have_before_ ? match(from, after_) : Match{};
    if (have_older_ && have_before_ && !far.cut && !show_.empty()) {
        static thread_local VuState saved;
        mark(kick_ * 2, 0, 0);
        saved.save();
        blend(from, after_, far, t, words_);
        send(words_);
        saved.restore();
        for (const auto &c : show_) ps2::gif::transfer(3, c.data.data(), c.arg1);
        mark(kick_ * 2 + 1, kMade, t), ++stats_.drawn;
    } else if (have_older_ && have_before_) ++stats_.cuts;
    replay();
    ps2::gif::vif1_idle();
    std::swap(older_, before_), std::swap(before_, after_);
    have_older_ = have_before_, have_before_ = true;
}

void Cadence::privileged(std::uint32_t address, std::uint64_t value) {
    if ((address & 0xFFF00000u) != kMark) return host_.privileged(address, value);
    const auto now = static_cast<std::int64_t>(util::now_ns());
    if (address & kBegin) {
        // Última oportunidad de no dibujarla: aquí ya se sabe cuánto va por detrás el render.
        skipping_ = !(address & kUnmeasured) && !worth_it(value);
        begun_ns_ = now;
        if (image_log_.is_open()) image_log_ << "empieza " << value << ' ' << static_cast<double>(now - instant_ns(value)) / 1e6 << '\n';
        return;
    }
    if (skipping_) {
        skipping_ = false, ++stats_.dropped_render, ++troubles_;
        cost_ms_ = std::max(1.0, cost_ms_.load() * 0.9);  // si la medida se quedó alta, se vuelve a probar
        return;
    }
    if (address & kMade) cost_ms_ = cost_ms_.load() * 0.8 + std::min(static_cast<double>(now - begun_ns_) / 1e6, 40.0) * 0.2;
    ++stats_.images, stats_.original += !(address & kMade);
    host_.renderer()->commit_picture();  // sin esto se repetiría la última compuesta en este VBlank
    if (options_.hash || !options_.images.empty()) capture(value, address & kMade);
    if (options_.window) present(value, !(address & kUnmeasured));
}

void Cadence::capture(std::uint64_t number, bool made) {
    const std::uint64_t field = options_.verify ? number / 2 : number * 50 / options_.fps;
    const bool keep = !options_.images.empty() && field >= options_.first && field <= options_.last;
    coregs::ScanoutRequest shot;
    if ((!keep && !options_.hash) || !host_.renderer()->scanout(shot)) return;
    std::uint64_t h = 1469598103934665603ull;
    for (const auto p : shot.pixels) h = (h ^ (p & 0xFFFFFF)) * 1099511628211ull;
    ++(h == last_hash_ ? stats_.repeated : stats_.distinct);
    last_hash_ = h;
    if (image_log_.is_open()) image_log_ << number << ' ' << made << ' ' << std::hex << h << std::dec << '\n';
    if (!keep) return;
    char name[32];
    std::snprintf(name, sizeof name, "%08llu.ppm", static_cast<unsigned long long>(number));
    std::ofstream out(options_.images / name, std::ios::binary);
    out << "P6\n" << shot.width << ' ' << shot.height << "\n255\n";
    std::vector<char> rgb(shot.pixels.size() * 3);
    for (std::size_t i = 0; i < shot.pixels.size(); ++i)
        for (int c = 0; c < 3; ++c) rgb[i * 3 + static_cast<std::size_t>(c)] = static_cast<char>(shot.pixels[i] >> (8 * c));
    out.write(rgb.data(), static_cast<std::streamsize>(rgb.size()));
}

// Cada imagen sale en su instante más un margen, el mínimo con el que las últimas llegaron a tiempo. Se ajusta solo: sube deprisa y baja
// despacio, y nunca pasa de kMaxMargin; más allá se renuncia a imágenes.
void Cadence::present(std::uint64_t number, bool measured) {
    if (!host_.compose(static_cast<double>(number) * 50 / options_.fps)) return;
    const auto clock = [] { return static_cast<std::int64_t>(util::now_ns()); };
    const std::int64_t instant = instant_ns(number);
    std::int64_t now = clock();
    if (std::abs(now - instant) > 1'000'000'000) measured = false;  // de antes de cargar un estado, o sin reloj todavía
    if (image_log_.is_open()) image_log_ << "lista " << number << ' ' << static_cast<double>(now - instant) / 1e6 << ' ' << measured << '\n';
    double margin = margin_ms_.load();
    if (measured) {
        delays_[delay_at_++ % delays_.size()] = static_cast<double>(now - instant) / 1e6;
        auto sorted = delays_;
        std::nth_element(sorted.begin(), sorted.end() - 2, sorted.end());  // una suelta no decide
        const double want = std::clamp(*(sorted.end() - 2) + kSpareMargin, 0.0, kMaxMargin);
        margin += std::clamp(want - margin, -0.05, 1.0);
        margin_ms_ = margin;
    }
    const std::int64_t due = instant + static_cast<std::int64_t>(margin * 1e6);
    if (zero_ns_.load() && now < due && due - now < 60'000'000) {
        const auto waited_for = [&] { return urgent_.load(std::memory_order_relaxed) || number < hurry_.load(std::memory_order_relaxed); };
        while (due - now > 500'000 && !waited_for()) util::sleep_until_ns(static_cast<std::uint64_t>(std::min(due - 500'000, now + 2'000'000))), now = clock();
        while ((now = clock()) < due && !waited_for()) std::this_thread::yield();
    }
    const double behind = static_cast<double>(now - due) / 1e6;
    ++stats_.shown;
    if (measured) stats_.late += behind > 2, troubles_ += behind > 2, stats_.worst_late_ms = std::max(stats_.worst_late_ms, behind);
    if (last_shown_ns_) stats_.gaps.push_back(static_cast<float>(static_cast<double>(now - static_cast<std::int64_t>(last_shown_ns_)) / 1e6));
    stats_.margins.push_back(static_cast<float>(static_cast<double>(now - instant) / 1e6));
    last_shown_ns_ = static_cast<std::uint64_t>(now);
    host_.show_image(number);
}

}
