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
#include <numeric>
#include <utility>

namespace alchemy::cadence {
namespace {

using namespace ps2::gs;
constexpr std::uint32_t kMark = 0xD8600000u;  // no es una dirección del GS: órdenes del hilo del VU1 al de render, en su orden
enum Flag : std::uint32_t { kMade = 8, kBegin = 16, kUnmeasured = 32 };
constexpr double kMaxMargin = 20, kMaxMarginAfterRead = 36, kSpareMargin = 0.7;  // ms
constexpr std::size_t kSceneWords = 4096;
constexpr std::uint64_t kLateGame = 15'000'000;  // ns: el juego empieza un campo así de tarde
constexpr std::int64_t kSpill = 4'000'000;        // ns: la gráfica no recibe la escena siguiente hasta unos ms después de que llegue al VU1
constexpr int kRest = 50, kMaxRest = 1600;       // escenas sin imágenes de más después de eso: de dos segundos a un minuto
constexpr double kReserveLate = 1, kReserveLost = 6, kMinReserve = 6, kMaxReserve = 12;  // ms: lo que sube el margen al ir tarde y al perder un campo. Con 16 la gráfica de una integrada no admitía ninguna
constexpr double kVuReserve = 4;                  // ms: lo más que se le pide de ese margen al VU1. Lo aprende la gráfica, y entero apagaba el campo
constexpr int kBreath = 3;                       // las que se saltan con solo ir tarde
constexpr int kFine = 50, kFineAfter = 1500;      // seguidas y a tiempo para aflojar el margen: dos segundos, o un minuto si ya se perdió un campo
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

// ¿Cierra la vía PATH3? Así empieza el juego una lectura del GS: MSKPATH3, una espera y las órdenes de la copia.
bool closes_path3(const std::uint8_t *data, std::uint32_t skip, std::uint32_t words) {
    const auto *w = reinterpret_cast<const std::uint32_t *>(data);
    bool closed = false;
    for (std::uint32_t i = skip; i < words; ++i) {
        const auto c = w[i] >> 24 & 0x7F;
        if (c == 0x06) closed = w[i] & 0x8000;
        else if (c != 0x00 && c != 0x10 && c != 0x11 && c != 0x13) break;
    }
    return closed;
}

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
    if (options_.depth != Depth::off) lane_ = std::make_unique<DepthLane>(options_.depth_ignore_holes);
    vu_ = std::thread([this] { lane_ ? handed_loop() : vu_loop(); });
}

void Cadence::stop() {
    if (!vu_.joinable()) return;
    ps2::stop_vu_thread(), vu_.join();
    host_.finish();  // el hilo de render deja de usar este objeto antes de que desaparezca
    stats_.margin_ms = margin_ms_.load();
    if (observer() == this) set_observer(&host_, true);
}

void Cadence::pace(std::uint64_t field, std::uint64_t due_ns, bool lost) {
    if (!favoured_) favoured_ = true, util::favour_this_thread();  // con pocos núcleos, las imágenes de más no le quitan el suyo al juego
    if (lost) lost_.store(true, std::memory_order_relaxed);
    else if (util::now_ns() > due_ns + kLateGame) late_.store(true, std::memory_order_relaxed);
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
                fence();
                continue;
            }
            if (h.type == queue::kVif1 && streamed_ && !affordable_ && stream_words_ >= kSceneWords) {
                // No caben imágenes de más: se ejecuta sin guardar copia, como en el bucle original.
                const auto start = std::chrono::steady_clock::now();
                ps2::vif::transfer(1, payload, h.arg0, h.arg1);
                stream_ms_ += since(start), stream_words_ += h.arg0 * 4u - h.arg1, lean_ = true;
                in.pop(h);
                continue;
            }
            handle({h.type, h.arg0, h.arg1, {payload, payload + h.bytes}});
            in.pop(h);
        }
        in.wait_for_work(50);
    }
}

// Alguien necesita la máquina como la dejó el juego. La valla solo la baja el bucle original; el hilo que emula espera, así que aquí se puede
// escribir en su cola.
void Cadence::fence() {
    hurry();
    if (waiting_) extras(false);
    settle();
    if (!group_.empty()) ++stats_.mixed, broken_ = true, replay();
    queue::vu().post(queue::kStop, 0, 0, nullptr, 0);
    ps2::run_vu_thread(false);
    queue::role() = queue::Role::Vu;
}

void Cadence::handle(const Message &m) {
    const auto bytes = static_cast<std::uint32_t>(m.data.size());
    const auto forward = [&] { queue::render().post(static_cast<queue::Type>(m.type), m.arg0, m.arg1, m.data.data(), bytes); };
    const bool probe = m.type == queue::kVif1 || m.type == queue::kPath3Idle || m.type == queue::kPresent || m.type == queue::kVif1Write || m.type == queue::kPrivileged || m.type == queue::kDownload;
    if (waiting_ && !probe) extras(m.type == queue::kVblank || m.type == queue::kGif || m.type == queue::kSetCrt);
    switch (m.type) {
    case queue::kVif1:
        if (waiting_) closed_ |= closes_path3(m.data.data(), m.arg1, m.arg0 * 4);
        if (asked_ && group_.empty()) {
            // La orden suelta con la que el juego vuelve a abrir PATH3 tras la lectura: en su sitio, sin tomarla por una escena.
            group_.push_back(m);
            const bool mask = only_mask();
            if (mask) flush_mask();
            else group_.clear();
            asked_ = false;
            if (mask) return;
        }
        if (group_.empty() && reading_.load(std::memory_order_relaxed)) {
            // El juego está leyendo del GS en cada escena: esta se dibuja según llega, como en el original, y se guarda para las de más.
            next_scene_ns_.store(static_cast<std::int64_t>(util::now_ns() + interval_ * 20'000'000), std::memory_order_relaxed);
            hurry();  // el render no aguarda más al instante de las de antes: tendría esta escena, y la lectura, detrás
            // Si las de más ya han salido, el cierre de PATH3 no empieza una escena: va a leer esta, y en la gráfica está la última intermedia.
            // Hay que volver a dibujarla: el sol se ocultaba o no según una imagen que el juego no había hecho (docs/DEPTHHLE.md).
            if (owed_ && done_ && !closes_path3(m.data.data(), m.arg1, m.arg0 * 4)) run_deferred();
            else settle();
            streamed_ = true, lean_ = false, stream_ms_ = 0, stream_words_ = 0;
        }
        group_.push_back(m);
        if (streamed_) {
            const auto start = std::chrono::steady_clock::now();
            ps2::vif::transfer(1, m.data.data(), m.arg0, m.arg1);
            stream_ms_ += since(start), stream_words_ += m.arg0 * 4u - m.arg1;
        }
        if (waiting_ && read_ && only_mask()) replay(), extras(true);  // la lectura está contestada y el juego ya sigue
        return;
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
    if (simple && !group_.empty() && only_mask()) flush_mask();
    if (owed_ && simple && group_.empty()) return deferred_.push_back(m);
    if (m.type == queue::kDownload && !reading_.load(std::memory_order_relaxed) && !read_) ++stats_.unforeseen;
    read_ |= m.type == queue::kDownload;
    if (m.type == queue::kDownload) foreseen_ = false;
    if (!simple) hurry();
    settle();  // lee del GS o lo reinicia: tiene que encontrarlo como lo dejaría el juego
    if (!group_.empty()) ++stats_.mixed, broken_ = true, replay();
    switch (m.type) {
    case queue::kVif1Write: return ps2::vif::write(1, m.arg0, m.arg1);
    case queue::kGif: return ps2::gif::transfer(static_cast<int>(m.arg0), m.data.data(), m.arg1);
    case queue::kGifReset: ps2::gif::drop_held(); return forward();
    case queue::kDownload:
        forward();
        if (m.arg1 && lane_) offer();
        return overlap();
    case queue::kVuReset: forget(), ps2::vif::reset_vu_side(), ps2::vu::reset(); return;
    default: return forward();
    }
}

// El juego está parado esperando al render, para leer del GS o guardar: lo ya encargado se enseña sin aguardar a su instante.
void Cadence::hurry() { hurry_.store(next_, std::memory_order_relaxed); }

// Después de leer del GS, el juego manda por el VIF1 una orden suelta, MSKPATH3, sin lista detrás. No es el principio de una escena.
bool Cadence::only_mask() const {
    return std::all_of(group_.begin(), group_.end(), [](const Message &m) {
        const auto *w = reinterpret_cast<const std::uint32_t *>(m.data.data());
        return std::all_of(w + m.arg1, w + m.arg0 * 4, [](std::uint32_t code) { const auto c = code >> 24 & 0x7F; return c == 0x00 || c == 0x06; });
    });
}

// Se ejecuta en su sitio, o detrás de la imagen que aún se debe.
void Cadence::flush_mask() {
    if (!owed_) return replay();
    deferred_.insert(deferred_.end(), std::make_move_iterator(group_.begin()), std::make_move_iterator(group_.end()));
    group_.clear();
}

// La lectura ya está pedida y el render atiende en orden: lo que se mande ahora se dibuja después de leer, y el juego recibe el valor exacto.
// Las de más no esperan a que le llegue: aprovechan lo que el VU1 tiene libre mientras la gráfica acaba la escena. PATH3, por donde va la copia
// a la pantalla, se queda abierta; el juego, parado hasta la respuesta, es lo primero que manda después.
void Cadence::overlap() {
    if (!waiting_ || !closed_) return;
    alignas(16) constexpr std::uint32_t open[4] = {0x06000000u, 0, 0, 0};
    ps2::vif::transfer(1, reinterpret_cast<const std::uint8_t *>(open), 1);
    asked_ = true;
    extras(true);
}

void Cadence::replay() {
    if (!std::exchange(streamed_, false))
        for (const auto &m : group_) ps2::vif::transfer(1, m.data.data(), m.arg0, m.arg1);
    group_.clear();
}

void Cadence::run_deferred() {
    owed_ = done_ = false;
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
    return static_cast<double>(static_cast<std::int64_t>(util::now_ns()) - instant_ns(number)) / 1e6 + cost_ms_.load() < max_margin() + 2;
}

// Lo mismo en el hilo de render, con el juego leyendo del GS: la escena siguiente, y la lectura que espera el juego, van detrás de esta imagen.
bool Cadence::in_time(std::uint64_t number, std::int64_t now) const {
    if (!options_.window || !reading_.load(std::memory_order_relaxed)) return true;
    if (number < hurry_.load(std::memory_order_relaxed)) return false;  // la siguiente ya ha llegado y espera detrás: el plazo guardado es el suyo, no el de esta
    if (!gpu_extra_ms_ && gpu_extras_) return false;  // aún no se sabe lo que cuestan: una de prueba por escena, y con esa se mide
    const auto ns = [](double ms) { return static_cast<std::int64_t>(ms * 1e6); };
    const std::int64_t ready = std::max(now + ns(cost_ms_.load()), std::max(now, gpu_until_ns_) + ns(gpu_extra_ms_));
    return ready < next_scene_ns_.load(std::memory_order_relaxed) + kSpill - ns(reserve_ms_.load(std::memory_order_relaxed));
}

// La lectura vacía la gráfica: lo que ha trabajado desde la anterior es una escena y las de más que hubiera.
bool Cadence::read_image(std::uint8_t *data, std::uint32_t qwords) {
    const bool ok = host_.read_image(data, qwords);
    if (options_.depth == Depth::check) compare(data, qwords);
    if (!options_.window) return ok;
    const double busy = static_cast<double>(host_.renderer()->render_counters().gpu_busy_ns) / 1e6, spent = busy - std::exchange(gpu_seen_ms_, busy);
    const int extras = std::exchange(gpu_extras_, 0), refused = std::exchange(gpu_refused_, 0);
    if (extras || refused) answer_.store(extras ? Answer::drawn : Answer::refused, std::memory_order_relaxed);
    const auto learn = [](double &v, double ms) { v += (ms - v) * (v ? 0.1 : 1); };
    if (spent > 0 && spent < 200) {
        if (!extras) learn(gpu_scene_ms_, spent);
        else if (gpu_scene_ms_) learn(gpu_extra_ms_, std::max(0.0, spent - gpu_scene_ms_) / extras);
    }
    return ok;
}

void Cadence::mark(std::uint64_t number, std::uint32_t flags, float t) {
    queue::render().post(queue::kPrivileged, kMark | flags, 0, &number, sizeof number);
    if (log_.is_open() && !(flags & (kBegin | kRegisters))) log_ << number << ' ' << now_ << ' ' << (flags & kMade ? 1 : 0) << ' ' << t << '\n';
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
    host_.repeat(false);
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
    if (waiting_) extras(true);
    const bool lean = std::exchange(lean_, false);
    // Con el juego leyendo del GS, la escena ya está dibujada: primero sale la respuesta, y analizarla viene después, si hay para qué.
    const bool answered = streamed_ && read_ && !options_.verify && kick_ && now_ > kick_ && now_ - kick_ <= 2;
    if (answered) {
        begin_scene(), scene_cost(stream_ms_);
        const bool all = expect(lean);
        ps2::gif::vif1_idle();
        if (all) {
            streamed_ = read_ = have_before_ = false, reading_ = waiting_ = unread_ = true;
            return group_.clear();
        }
        if (!lean) {
            settle();
            streamed_ = read_ = false, reading_ = waiting_ = true;
            extra_show_ = show_;
            raw_.swap(group_);
            return group_.clear();
        }
    }
    if (lean) return forget(), replay(), ps2::gif::vif1_idle();  // el juego ha dejado de leer: la próxima se guarda entera
    after_.words.clear();
    for (const auto &m : group_) {
        const auto *w = reinterpret_cast<const std::uint32_t *>(m.data.data());
        after_.words.insert(after_.words.end(), w + m.arg1, w + m.arg0 * 4);
    }
    after_.parse();
    if (!after_.drawn()) {
        settle(), forget(), replay();
        if (!answered) ps2::gif::vif1_idle();
        return;
    }
    if (!answered) begin_scene();
    if (options_.verify) return verify_scene();
    flat_ = false;
    Match m;
    if (have_before_ && options_.blend) {
        m = match(before_, after_);
        m.cut |= feeds_back(show_);
        stats_.match_ms += m.ms, stats_.worst_match_ms = std::max(stats_.worst_match_ms, m.ms);
        stats_.matrices += m.matrices, stats_.matched += m.matched, stats_.moved += m.moved, stats_.held += m.held, stats_.cuts += m.cut;
    }
    const bool usable = options_.blend && have_before_ && !m.cut && !show_.empty();
    const bool read = std::exchange(read_, false);
    // La primera lectura tras un rato sin leer encontraba sin dibujar esta escena y la anterior, y delante las de más: 45-78 ms con el juego parado
    // en la ROG Ally X, y el sonido cortado. Avisados, las dos se adelantan mientras el juego sigue con lo suyo. Si DepthHLE contesta, no hace falta.
    const bool expected = options_.expects_read && options_.expects_read();
    const bool foreseen = expected && !read && !(lane_ && lane_->awake() && lane_->trusted());
    stats_.false_alarms += std::exchange(foreseen_, foreseen);
    stats_.foreseen += foreseen;
    if (foreseen) hurry();
    const bool reads = read || foreseen;
    reading_.store(reads, std::memory_order_relaxed);
    if (reads) {
        // Tras la escena anterior, el juego leyó del GS y se quedó esperando. Esta se dibuja ya, tal cual, para contestarle cuanto antes; las
        // de más van detrás, con el juego en marcha, y todas son renunciables.
        if (owed_ && done_) run_deferred();
        else settle();
        if (!answered) {
            expect(false);
            const bool streamed = streamed_;
            replay();
            scene_cost(streamed ? stream_ms_ : since(kicked_));
            ps2::gif::vif1_idle();
        } else replay();
        for (auto &pair : m.pairs) std::swap(pair.old_at, pair.new_at);
        extra_ = std::move(m), extra_usable_ = usable, extra_show_ = show_, waiting_ = true;
        return;
    }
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

void Cadence::begin_scene() {
    ++stats_.scenes;
    if (kick_ && now_ - kick_ >= 1 && now_ - kick_ <= 2) interval_ = now_ - kick_;
    kick_ = now_, scene_end_ = now_ + interval_, flat_ = false;
    host_.repeat(false);
}

void Cadence::scene_cost(double ms) { scene_ms_ += (ms - scene_ms_) * (scene_ms_ ? 0.1 : 1); }

// En pantalla está la escena anterior, exacta: sirve para su propio instante, y para todos si no hay tiempo de hacer otras (devuelve true).
// Se manda una vez: repetir la misma imagen tenía al render esperando al instante de cada una, y al juego detrás.
// Y se manda después de contestar (extras): componerla a pantalla completa delante de la lectura también la retrasaba.
bool Cadence::expect(bool lean) {
    const bool all = !affordable() || lean;
    for (bool first = true; at(next_) < field_at(scene_end_) && (all || at(next_) <= field_at(kick_)); ++next_)
        if (std::exchange(first, false)) known_ = next_, known_t_ = all ? -2.0f : 0.0f, knows_ = true;
        else ++stats_.dropped_vu;
    kicked_ = std::chrono::steady_clock::now();
    host_.repeat(all && options_.window);
    return all;
}

double Cadence::vu_reserve() const { return std::min(reserve_ms_.load(), kVuReserve); }

// ¿Cabe alguna entre una escena y la siguiente? El VU1 las hace una a una, y si se pasa retrasa la lectura que espera el juego. Con que quepa
// la primera vale: extras() mira la hora antes de cada una.
bool Cadence::affordable() {
    if (!options_.window) return true;
    const unsigned step = options_.fps * static_cast<unsigned>(interval_);  // en cincuentavos de imagen
    const double extra = step / 50.0 - std::gcd(step, 50u) / 50.0, room = static_cast<double>(interval_) * 20;
    // Ir tarde es normal cuando el juego espera a la gráfica en cada escena, con ellas o sin ellas: basta un respiro.
    const bool ours = tried_ && stats_.scenes - tried_ <= 3;
    if (late_.exchange(false, std::memory_order_relaxed)) {
        rest_ = std::max(rest_, kBreath), fine_ = 0;
        if (ours) reserve_ms_ = std::min(kMaxReserve, reserve_ms_.load() + kReserveLate);  // antes de llegar a perder uno
    }
    if (lost_.exchange(false, std::memory_order_relaxed)) {
        // Por ellas: tras un descanso se exige más margen, y cada vez se tarda más en volver a probar.
        if (ours) {
            next_rest_ = std::clamp(next_rest_ * 2, kRest, kMaxRest);
            rest_ = next_rest_, reserve_ms_ = std::min(kMaxReserve, reserve_ms_.load() + kReserveLost), burnt_ = true;
        } else rest_ = std::max(rest_, kRest);
        fine_ = 0;
    }
    // El render no ha dibujado ninguna de las de una escena: el VU1 trabaja para nada y no se ve ni la imagen del juego. Se descansa, cada vez más.
    if (const auto answer = answer_.exchange(Answer::none, std::memory_order_relaxed); answer == Answer::drawn) refused_rest_ = 0;
    else if (answer == Answer::refused) {
        // Si tras varios descansos sigue sin admitir ninguna, sobra margen: sin aflojarlo aquí no se saldría nunca.
        if (refused_rest_ == kRest && reserve_ms_.load() > kMinReserve) reserve_ms_ = std::max(kMinReserve, reserve_ms_.load() - 1);
        rest_ = std::max(rest_, refused_rest_ = std::clamp(refused_rest_ * 2, kBreath, kRest));
    }
    if (rest_ > 0) return --rest_, affordable_ = false;
    if (affordable_ && ++fine_ >= (burnt_ ? kFineAfter : kFine)) next_rest_ = 0, fine_ = 0, reserve_ms_ = std::max(0.0, reserve_ms_.load() - 1);
    return affordable_ = answer_ms_ + scene_ms_ + std::min(extra, 1.0) * (extra_ms_ ? extra_ms_ : scene_ms_) + vu_reserve() < room * (affordable_ ? 1.0 : 0.9);
}

// Una escena que se dibuja encima de lo que hay en pantalla (el desenfoque al entrar en combate) ve también las intermedias, que pasan por ahí: cada
// una daba otra vuelta al efecto, y la partida guardaba esa captura. En esas escenas se enseñan solo las imágenes del juego.
bool Cadence::feeds_back(const std::vector<Message> &show) {
    targets_.clear(), copied_.clear();
    for (const auto &c : show) frame_targets(reinterpret_cast<const std::uint32_t *>(c.data.data()), static_cast<std::uint32_t>(c.data.size() / 4), targets_, copied_);
    std::erase_if(targets_, [&](std::uint32_t t) { return std::find(copied_.begin(), copied_.end(), t) != copied_.end(); });  // el búfer de trabajo no es el que se ve
    const bool yes = before_.feeds(targets_, copied_) || after_.feeds(targets_, copied_);
    stats_.feedback += yes;
    return yes;
}

// La escena que ya está dibujada, contra la anterior. Va detrás de la petición de lectura: son varios milisegundos, y el juego espera.
void Cadence::analyse() {
    after_.words.clear();
    for (const auto &m : raw_) {
        const auto *w = reinterpret_cast<const std::uint32_t *>(m.data.data());
        after_.words.insert(after_.words.end(), w + m.arg1, w + m.arg0 * 4);
    }
    raw_.clear();
    after_.parse();
    Match m;
    extra_usable_ = options_.blend && have_before_ && after_.drawn() && !extra_show_.empty();
    if (extra_usable_) {
        m = match(before_, after_);
        m.cut |= feeds_back(extra_show_);
        stats_.match_ms += m.ms, stats_.worst_match_ms = std::max(stats_.worst_match_ms, m.ms);
        stats_.matrices += m.matrices, stats_.matched += m.matched, stats_.moved += m.moved, stats_.held += m.held, stats_.cuts += m.cut;
        extra_usable_ = !m.cut;
        for (auto &pair : m.pairs) std::swap(pair.old_at, pair.new_at);
    }
    extra_ = std::move(m);
}

// Las imágenes entre la escena anterior y la última, cuando esta ya está dibujada: salen de su propia lista, hacia atrás, y así encuentran
// sus texturas. La imagen del juego deja de estar en la memoria gráfica: se debe otra vez, por si alguien la necesita exacta.
void Cadence::extras(bool wanted) {
    waiting_ = closed_ = false;
    if (std::exchange(knows_, false)) mark(known_, 0, known_t_);
    if (!raw_.empty()) analyse();
    answer_ms_ += (since(kicked_) - answer_ms_) * (answer_ms_ ? 0.1 : 1);
    if (std::exchange(unread_, false)) return;  // solo se medía: no cabía ninguna y la escena no se ha analizado
    static thread_local VuState saved;
    saved.save();
    bool drew = false;
    for (; at(next_) < field_at(scene_end_); ++next_) {
        const std::uint64_t place = at(next_), from = field_at(kick_);
        const float t = place <= from ? 0.0f : static_cast<float>(place - from) / static_cast<float>(interval_ * options_.fps);
        if (!wanted) {
            ++stats_.dropped_vu;  // van a guardar o a cargar la máquina: se queda como la dejó el juego
        } else if (!extra_usable_ || extra_.pairs.empty()) {
            mark(next_, 0, extra_usable_ ? t : -2);
        } else if (!worth_it(next_) || (options_.window && since(kicked_) + scene_ms_ + (extra_ms_ ? extra_ms_ : scene_ms_) + vu_reserve() > static_cast<double>(interval_) * 20)) {
            ++stats_.dropped_vu, ++troubles_;
        } else {
            mark(next_, kBegin);
            const auto start = std::chrono::steady_clock::now();
            blend(after_, before_, extra_, 1 - t, words_);
            stats_.blend_ms += since(start);
            send(words_);
            saved.restore();
            for (const auto &c : extra_show_) ps2::gif::transfer(3, c.data.data(), c.arg1);
            mark(next_, kMade, t);
            const double ms = since(start);
            extra_ms_ += (ms - extra_ms_) * (extra_ms_ ? 0.1 : 1);
            ++stats_.drawn, drew = true, tried_ = stats_.scenes;
        }
    }
    std::swap(before_, after_);
    have_before_ = before_.drawn();
    owed_ = done_ = drew;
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
    if (address & kRegisters) return take_registers();
    const auto now = static_cast<std::int64_t>(util::now_ns());
    if (address & kBegin) {
        // Última oportunidad de no dibujarla: aquí ya se sabe cuánto va por detrás el render.
        skipping_ = !(address & kUnmeasured) && !(worth_it(value) && in_time(value, now));
        begun_ns_ = now;
        if (image_log_.is_open()) image_log_ << "empieza " << value << ' ' << static_cast<double>(now - instant_ns(value)) / 1e6 << '\n';
        return;
    }
    if (skipping_) {
        ++gpu_refused_, skipping_ = false, ++stats_.dropped_render, ++troubles_;
        cost_ms_ = std::max(1.0, cost_ms_.load() * (reading_.load(std::memory_order_relaxed) ? 0.98 : 0.9));  // si la medida se quedó alta, se vuelve a probar
        return;
    }
    if (address & kMade && reading_.load(std::memory_order_relaxed)) ++gpu_extras_, gpu_until_ns_ = std::max(begun_ns_, gpu_until_ns_) + static_cast<std::int64_t>(gpu_extra_ms_ * 1e6);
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

// Las imágenes de más empiezan más tarde cuando el juego lee del GS en cada escena: se le contesta antes.
// Con DepthHLE también: el juego no espera a la gráfica, pero sí a que la escena se ejecute aparte, y termina de mandarla después.
double Cadence::max_margin() const { return reading_.load(std::memory_order_relaxed) || (lane_ && lane_->awake()) ? kMaxMarginAfterRead : kMaxMargin; }

void Cadence::wait_for(std::int64_t due, std::uint64_t number) const {
    const auto hurried = [&] { return urgent_.load(std::memory_order_relaxed) || number < hurry_.load(std::memory_order_relaxed); };
    std::int64_t now = static_cast<std::int64_t>(util::now_ns());
    while (due - now > 500'000 && !hurried()) util::sleep_until_ns(static_cast<std::uint64_t>(std::min(due - 500'000, now + 2'000'000))), now = static_cast<std::int64_t>(util::now_ns());
    while (static_cast<std::int64_t>(util::now_ns()) < due && !hurried()) std::this_thread::yield();
}

// Cada imagen sale en su instante más un margen, el mínimo con el que las últimas llegaron a tiempo. Se ajusta solo: sube deprisa y baja
// despacio, y nunca pasa de kMaxMargin; más allá se renuncia a imágenes.
void Cadence::present(std::uint64_t number, bool measured) {
    // La anterior ya está compuesta y esta la taparía: primero se enseña, en su instante si nadie tiene prisa.
    if (const auto held = static_cast<std::int64_t>(host_.later_due())) wait_for(held, number - 1), host_.show_later();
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
        const double want = std::clamp(*(sorted.end() - 2) + kSpareMargin, 0.0, max_margin());
        margin += std::clamp(want - margin, -0.05, 1.0);
        margin_ms_ = margin;
    }
    const std::int64_t due = instant + static_cast<std::int64_t>(margin * 1e6);
    // Mientras llega su instante, el hilo de render sigue con lo del juego.
    if (zero_ns_.load() && now < due && due - now < 60'000'000 && !urgent_.load(std::memory_order_relaxed)) host_.later(static_cast<std::uint64_t>(due), [=, this] { show(number, instant, due, measured); });
    else show(number, instant, due, measured);
}

void Cadence::show(std::uint64_t number, std::int64_t instant, std::int64_t due, bool measured) {
    const auto now = static_cast<std::int64_t>(util::now_ns());
    const double behind = static_cast<double>(now - due) / 1e6;
    ++stats_.shown;
    if (measured) stats_.late += behind > 2, troubles_ += behind > 2, stats_.worst_late_ms = std::max(stats_.worst_late_ms, behind);
    if (last_shown_ns_) stats_.gaps.push_back(static_cast<float>(static_cast<double>(now - static_cast<std::int64_t>(last_shown_ns_)) / 1e6));
    stats_.margins.push_back(static_cast<float>(static_cast<double>(now - instant) / 1e6));
    last_shown_ns_ = static_cast<std::uint64_t>(now);
    host_.show_image(number);
}

}
