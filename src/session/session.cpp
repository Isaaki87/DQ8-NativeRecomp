// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "session/session.hpp"
#include "session/control.hpp"
#include "session/section_hashes.hpp"
#include "ee/native_code.hpp"
#include "clock/relojes.hpp"
#include "cadence/cadence.hpp"
#include "hle/vu1_aparte.hpp"
#include "gfx/gs_host.hpp"
#include "gfx/window.hpp"
#include "audio/device.hpp"
#include "audio/wav.hpp"
#include "util/sleep.hpp"
#include "zing/player.hpp"
#include "zing/playing.hpp"
#include "launch/dq8_camera.hpp"
#include "launch/dq8_pal.hpp"
#include "launch/menu_pilot.hpp"
#include "memcard/memcard.hpp"
#include "save/adventure_save.hpp"
#include "util/lock.hpp"
#include "whack/ledger.hpp"
#include "whack/pal.hpp"
#include "whack/whack.hpp"

#include "ps2/generated.hpp"
#include "ps2/memory.hpp"
#include "ps2/system.hpp"

#include <chrono>
#include <fstream>
#include <future>
#include <charconv>
#include <map>
#include <sstream>
#include <memory>
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <utility>

namespace alchemy::session {
namespace {

using launch::Start;

constexpr int kCaptureAttempts = 100;
constexpr std::uint64_t kCardPatience = 1500;  // 30 s esperando a que el juego termine de escribir en la tarjeta

// Un estado solo vale para el mismo runtime y el mismo motor: mezclarlos queda para la herramienta diferencial.
bool uses_native(const launch::LaunchConfig &c) { return c.engine == launch::Engine::native || (c.engine == launch::Engine::automatic && ee::available()); }
bool uses_native_vu1(const launch::LaunchConfig &c) { return c.vu1 == launch::Engine::native || (c.vu1 == launch::Engine::automatic && ee::vu1_available()); }

class Session {
public:
    Session(const launch::LaunchConfig &c, gfx::Window *window, Control *control) : config_(c), window_(window), control_(control), lock_(c.profile_dir()), slots_(c.profile_dir()), pilot_(prepare()) {}

    Result run() {
        read_replay();
        auto &o = ps2::g_options;
        o.pal = true, o.rate_forced = true, o.interpret = true;
        o.rtc = config_.console_clock;
        if (config_.language) o.osd_language = config_.language;
        o.disc_path = util::to_utf8(config_.disc);
        o.memcard_path = util::to_utf8(config_.card());
        o.max_frames = config_.stop_at;
        // La tarjeta la escribe el anfitrión: atómica y forzada a disco. Si falla, el runtime la mantiene pendiente y reintenta.
        o.store_memcard = [this](const std::uint8_t *data, std::size_t size) {
            try {
                mark_logs({data, size});
                util::write_atomic(config_.card(), {data, size}, util::Overwrite::yes);
                return true;
            }
            catch (const std::exception &e) { note("tarjeta-fallida", e.what()); return false; }
        };
        o.on_vblank = [this] { vblank(); };
        ps2::time_vu_programs() = !config_.timings.empty();  // dos consultas de reloj por programa: solo si se pide medir
        if (native()) result_.engine = "nativo-" + ee::register_native(config_.simd);  // lo que no esté traducido va al intérprete
        else ps2::register_units(nullptr, 0);  // tabla vacía: todo va al intérprete
        if (native_vu1()) ee::register_vu1(config_.simd), result_.engine += "+vu1";
        if (!config_.vu1_record.empty()) o.vu_record_dir = util::to_utf8(config_.vu1_record);
        if (!config_.misses.empty()) o.misses_path = util::to_utf8(config_.misses);
        if (!config_.trace.empty()) trace_.open(config_.trace);
        if (!config_.timings.empty()) timings_.open(config_.timings);
        if ((!config_.trace.empty() && !trace_) || (!config_.timings.empty() && !timings_)) throw std::runtime_error("no se pueden crear los ficheros de diagnostico");
        if (config_.frames_every) std::filesystem::create_directories(config_.frames);
        if (config_.frames_every && !config_.graphics.hardware) {
            o.frames_dir = util::to_utf8(config_.frames), o.frame_every = static_cast<std::uint32_t>(config_.frames_every);
        }
        if (config_.graphics.hardware) {
            wide_ = config_.aspect == launch::Aspect::wide_16_9;
            const launch::Graphics &g = config_.graphics;
            if (g.movies.height && window_) {
                // Solo mira: qué sectores lee el juego y qué imagen compone el GS. Sin restauradas, o si algo falla, se ve la original.
                try {
                    player_ = std::make_unique<zing::Player>(config_.disc, g.movies.folder, g.movies.height, g.movies.fps, zing::Placement{launch::dq8_pal::kMovieX, launch::dq8_pal::kMovieY});
                    o.on_disc_read = [this](std::uint32_t sector, std::uint32_t) { player_->on_read(sector); };
                    if (std::string why; !g.movies.background.empty()) {
                        if (zing::accompany(config_.disc, g.movies.folder, g.movies.height, g.movies.fps, !config_.aspect ? "juego" : g.wide ? "16:9" : "4:3", g.movies.background, g.movies.on_battery, why)) note("cinematicas-de-fondo", g.movies.background);
                        else note("cinematicas-de-fondo", "no: " + why);
                    }
                } catch (const std::exception &e) { note("cinematicas-originales", e.what()); }
            }
            open_graphics();
        }
        start_audio();
        std::uint32_t entry = 0;
        if (!ps2::load_elf(util::to_utf8(config_.elf), entry)) throw std::runtime_error("ejecutable ilegible");
        ps2::boot(entry, {"SLES_539.74"});
        if (!ps2::memcard_image()) throw std::runtime_error("la tarjeta del perfil no se pudo montar");
        // El juego debe ver exactamente la tarjeta del perfil: con otra, las partidas parecerían perdidas y lo guardado iría a otro sitio.
        std::error_code ec;
        if (std::filesystem::exists(config_.card(), ec) && util::read_file(config_.card(), 16u << 20) != *ps2::memcard_image()) throw std::runtime_error("la tarjeta montada no es la del perfil");
        if (config_.resume && !load(*config_.resume)) throw std::runtime_error("no se reanuda: " + result_.events.back().detail);
        start_whack();
        if (control_) {
            if (!ps2::save_state(boot_)) throw std::runtime_error("no se pudo guardar el arranque");
            pilot_ = launch::MenuPilot(launch::Goal{});  // hasta que la interfaz pida algo
            parked_ = true, park();
        }
        if (player_) util::favour_this_thread();  // el vídeo se prepara en otros hilos y con pocos núcleos no debe retrasar el juego
        pace_.start(util::now_ns());
        last_field_ = std::chrono::steady_clock::now();
        if (!left_) ps2::run();
        stop_audio();
        finish();
        stop_cadence();
        if (host_) host_->stop();
        if (window_ && !config_.no_pacing) result_.graphics += " perdidos=" + std::to_string(pace_.discarded()) + " esperas_render=" + std::to_string(behind_);
        if (player_) {
            const auto z = player_->stats();
            char text[480];
            std::snprintf(text, sizeof text, " zing=%dp%d reconocidas=%llu/%llu restauradas=%llu sin_version=%llu danadas=%u comparar_ms=%.2f/%.1f componer_ms=%.2f/%.1f preparar_ms=%.2f/%.1f recaidas=%u empieza_ms=%.0f vistas=", config_.graphics.movies.height, config_.graphics.movies.fps, static_cast<unsigned long long>(z.matched),
                          static_cast<unsigned long long>(z.watched), static_cast<unsigned long long>(z.restored), static_cast<unsigned long long>(z.missing), z.damaged, z.track_ms / static_cast<double>(std::max<std::uint64_t>(z.watched, 1)), z.worst_track_ms,
                          z.compose_ms / static_cast<double>(std::max<std::uint64_t>(z.matched, 1)), z.worst_compose_ms, z.prepare_ms / static_cast<double>(std::max<std::uint64_t>(z.prepared, 1)), z.worst_prepare_ms, z.relapses, z.late_ms);
            result_.graphics += text + z.movies;
        }
        return std::move(result_);
    }

private:
    // Con los ajustes de config_.graphics: el anfitrión gráfico y, en Modo PC, la cadencia.
    void open_graphics() {
        launch::Graphics g = config_.graphics;
        g.wide = wide_, g.frames_every = config_.frames_every, g.frames = config_.frames;
        if (g.experience == launch::Experience::pc) g.threads = 2;  // el tercero, el del VU1, lo pone la cadencia
        host_ = std::make_unique<gfx::GsHost>(g, window_);
        if (player_) host_->movies(player_.get());
        if (g.prepare_shaders && !g.shader_cache.empty()) host_->prepare_shaders([this](std::size_t done, std::size_t all) {
            if (control_) control_->shaders_total = static_cast<std::uint32_t>(all), control_->shaders = static_cast<std::uint32_t>(done);
        }, control_ ? control_->skip_shaders : never_);
        std::string error;
        if (!host_->start(error)) throw std::runtime_error("AlchemyGS no arranca: " + error);
        if (g.experience == launch::Experience::pc) {
            cadence::Options c;
            c.fps = g.fps, c.window = window_ && !config_.no_pacing;
            c.expects_read = [sky = launch::dq8_pal::SkyRead{}]() mutable { return sky.coming({ps2::g_ram, ps2::kRamSize}); };
            if (g.depth_hle) {
                // Sin programas VU1 traducidos para la segunda instancia iria por el interprete: se queda el camino de siempre, y se dice.
                if (hle::aparte::programs()) c.depth = cadence::Depth::on;
                else note("depthhle", "no: esta compilacion no lleva los programas VU1 que necesita");
            }
            cadence_ = std::make_unique<cadence::Cadence>(*host_, c);
            cadence_->start();
        }
        result_.graphics = host_->api() + " / " + host_->device();
    }
    void close_graphics() {
        stop_cadence();
        if (host_) host_->stop();
        cadence_.reset(), host_.reset();
        for (double &seen : host_seen_) seen = 0;
    }

    // En el punto seguro: se copia la máquina entera, se rehace la parte gráfica y se devuelve la máquina a donde estaba. La copia no depende de
    // la API, de la escala ni de la tarjeta. Si los ajustes nuevos no arrancan, se vuelve a los de antes y se dice por qué.
    void change_graphics(const launch::Graphics &next) {
        util::Bytes state;
        if (!ps2::save_state(state)) throw std::runtime_error("el juego no se puede detener ahora mismo; prueba otra vez");
        const launch::Graphics before = config_.graphics;
        std::string why;
        try {
            close_graphics();
            config_.graphics = next;
            open_graphics();
        } catch (const std::exception &e) {
            why = e.what(), config_.graphics = before;
            try { close_graphics(), open_graphics(); }
            catch (const std::exception &again) { rescue(state), throw std::runtime_error(result_.error = std::string("los graficos no vuelven a arrancar: ") + again.what()); }
        }
        if (!ps2::load_state(state.data(), state.size())) rescue(state), throw std::runtime_error(result_.error = "el runtime no pudo seguir tras cambiar los graficos");
        note("graficos", result_.graphics + (why.empty() ? "" : "; los pedidos no arrancan: " + why));
        if (!why.empty()) throw std::runtime_error(why);
    }
    // Lo último que queda si no hay gráficos: la partida, en un hueco libre de los guardados rápidos. La copia es anterior al fallo.
    void rescue(const util::Bytes &state) {
        if (parked_) return;
        for (int i = 1; i < 100; ++i) {
            if (slots_.exists(std::to_string(i))) continue;
            settle(), write_state(std::to_string(i), false, state, "0 ms"), settle();
            break;
        }
        ps2::halt("sin graficos");
    }

    // El sonido sale por su propio reloj: el hilo que simula solo deja las muestras y sigue.
    void start_audio() {
        if (!config_.audio.record.empty()) {
            recorder_ = std::make_unique<audio::WavWriter<std::int16_t>>(config_.audio.record);
            if (!recorder_->good()) throw std::runtime_error("no se puede crear la grabacion de audio");
        }
        if (window_ && !config_.no_pacing && config_.audio.enabled) {
            echo_ = std::make_unique<audio::EchoStream>(config_.audio.latency_ms * audio::kRate / 1000);
            device_ = std::make_unique<audio::Device>(*echo_, static_cast<float>(config_.audio.volume) / 100.0f, config_.audio.record_output);
            if (!config_.audio.measures.empty()) measures_.open(config_.audio.measures);
        }
        if (recorder_ || echo_) ps2::set_audio_sink([this](const std::int16_t *samples, std::size_t frames) {
            if (recorder_) recorder_->add(samples, frames);
            if (echo_ && !hurry_) echo_->push(samples, frames);
        });
    }

    // WHACK. Sin órdenes, sin canal y sin partidas marcadas en el perfil no existe: la sesión es la de siempre.
    void start_whack() {
        whack::Ledger ledger(config_.profile_dir());
        const bool used = control_ || config_.whack_channel || !config_.whack.empty();
        if (!used && ledger.empty()) return;
        ledger_ = std::move(ledger), logs_ = whack::read_logs(*ps2::memcard_image());
        whack_.emplace(std::span(ps2::g_ram, ps2::kRamSize), native());
        whack_->touched(resumed_modified_);
        for (const auto &o : config_.whack) {
            const auto order = whack::parse_order(o);
            if (order.is_value) whack_waiting_.push_back(order);  // hasta que haya partida
            else if (const auto why = whack_->apply(order)) throw std::runtime_error("WHACK: " + *why);
        }
        if (whack_->cheats().any()) note("whack", "trucos activos");
        if (config_.whack_channel) std::filesystem::create_directories(whack_dir()), report_whack("inicio", {});
    }

    std::filesystem::path whack_dir() const { return config_.profile_dir() / "whack"; }

    void report_whack(const std::string &id, const std::vector<std::string> &errors) {
        const auto s = whack::report(*whack_, id, errors, ledger_->marked(logs_));
        try { util::write_atomic(whack_dir() / "estado.json", {reinterpret_cast<const std::uint8_t *>(s.data()), s.size()}, util::Overwrite::yes); }
        catch (const std::exception &e) { note("whack", e.what()); }
    }

    void run_whack(std::uint64_t now) {
        // La marca de la partida que se carga desde el menú; en el título no hay ninguna.
        const launch::dq8_pal::TitleView title({ps2::g_ram, 32u << 20});
        using launch::dq8_pal::Screen;
        if (title.active()) {
            // Al aceptar, el juego vuelve a la pantalla del menú antes de irse: cuenta la última en la que se eligió algo.
            if (const int s = title.screen(); s == static_cast<int>(Screen::load_game)) title_screen_ = s, title_log_ = title.selected_log() + 1;
            else if (s == static_cast<int>(Screen::new_game)) title_screen_ = s;
            whack_->touched(false);
        } else if (title_screen_ >= 0 && title.in_game()) {
            const auto log = logs_.find(title_log_);
            whack_->touched(title_screen_ == static_cast<int>(Screen::load_game) && log != logs_.end() && ledger_->log_marked(log->second));
            title_screen_ = -1;
        }
        playing_for_ = whack_->playing() ? playing_for_ + 1 : 0;
        if (!whack_waiting_.empty() && playing_for_ > 50)
            for (const auto &o : std::exchange(whack_waiting_, {})) {
                const auto why = whack_->apply(o);
                note("whack", why ? "no: " + *why : o.key + "=" + o.value);
            }
        if (config_.whack_channel && now % 10 == 0) read_whack();
        whack_->tick();
    }

    // Antes de que la partida esté en marcha, lo que haya en memoria no es de nadie.
    void turn_camera() {
        if (!launch::dq8_pal::TitleView({ps2::g_ram, 32u << 20}).in_game() || (ledger_ && playing_for_ <= 50)) return camera_.forget();
        launch::dq8_pal::CameraControl camera({ps2::g_ram, 32u << 20});
        int wanted = control_->camera;
        // Si la interfaz lo cambia a la vez, gana ella.
        if (const int now = camera_.tick(camera, wanted); now != wanted) control_->camera.compare_exchange_strong(wanted, now);
    }

    void read_whack() {
        const auto file = whack_dir() / "ordenes.txt";
        std::error_code ec;
        if (!std::filesystem::exists(file, ec)) return;
        std::string id;
        std::vector<std::string> errors;
        try {
            const auto data = util::read_file(file, 64u << 10);
            std::filesystem::remove(file);  // si no se puede retirar, no se obedece: se repetiría en cada vuelta
            std::istringstream in(std::string(data.begin(), data.end()));
            for (std::string line; std::getline(in, line);) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty()) continue;
                if (line.starts_with("id=")) { id = line.substr(3); continue; }
                try {
                    const auto why = whack_->apply(whack::parse_order(line));
                    note("whack", why ? "no: " + *why : line);
                    if (why) errors.push_back(*why);
                } catch (const std::exception &e) { errors.push_back(e.what()); }
            }
        } catch (const std::exception &) { return; }  // el lanzador aún lo está escribiendo: a la siguiente
        report_whack(id, errors);
    }

    // Si algo falla aquí no se pierde la partida: solo su marca, y queda anotado.
    void mark_logs(std::span<const std::uint8_t> card) {
        if (!ledger_) return;
        try {
            auto logs = whack::read_logs(card);
            ledger_->saving(logs_, logs, whack_->touched());
            logs_ = std::move(logs);
        } catch (const std::exception &e) { note("whack", std::string("sin marcar: ") + e.what()); }
    }

    static std::string state_id(const save::Info &info) { return std::to_string(info.saved_at) + "-" + std::to_string(info.vblank); }

    void stop_cadence() {
        if (!cadence_) return;
        cadence_->stop();
        const auto c = cadence_->stats();
        char text[400];
        std::snprintf(text, sizeof text, " modo=pc limite=%u imagenes=%llu presentadas=%llu renunciadas=%llu tarde=%llu margen_ms=%.1f intermedias=%llu avisadas=%llu por_sorpresa=%llu avisos_de_mas=%llu", config_.graphics.fps, static_cast<unsigned long long>(c.images), static_cast<unsigned long long>(c.shown),
                      static_cast<unsigned long long>(c.dropped_vu + c.dropped_render), static_cast<unsigned long long>(c.late), c.margin_ms, static_cast<unsigned long long>(c.drawn), static_cast<unsigned long long>(c.foreseen), static_cast<unsigned long long>(c.unforeseen), static_cast<unsigned long long>(c.false_alarms));
        result_.graphics += text;
        if (!config_.graphics.depth_hle) return;
        auto d = cadence_->depth_report();
        std::sort(d.waits.begin(), d.waits.end());
        const auto q = [&](double p) { return d.waits.empty() ? 0.0 : static_cast<double>(d.waits[static_cast<std::size_t>(p * static_cast<double>(d.waits.size() - 1))]); };
        std::snprintf(text, sizeof text, " depthhle lecturas=%llu contesta=%llu rechaza=%llu ensaya=%llu dormido=%llu despierta=%llu contestar_ms=%.2f/%.2f/%.2f/%.2f ejecutar_ms=%.2f", static_cast<unsigned long long>(d.asked), static_cast<unsigned long long>(d.answered),
                      static_cast<unsigned long long>(d.refused), static_cast<unsigned long long>(d.rehearsed), static_cast<unsigned long long>(d.asleep), static_cast<unsigned long long>(d.wakes), q(.5), q(.95), q(.99), q(1), d.vu_ms / static_cast<double>(std::max<std::uint64_t>(1, d.core.reads)));
        result_.graphics += text;
    }

    void measure_audio(std::uint64_t now) {
        if (!measures_.is_open() || now % 50) return;
        const auto e = echo_->stats();
        const auto d = device_->stats();
        measures_ << now << " " << util::now_ns() << " " << e.in << " " << e.out << " " << e.underruns << " " << e.silent << " " << e.skips << " " << e.skipped << " " << e.queued * 1000 / audio::kRate << " " << (e.ratio - 1) * 1e6 << " "
                  << d.buffered_ms << " " << d.clock_ppm << " " << d.cpu_ms << " " << d.late << " " << ps2::subsystem_ms(ps2::Subsystem::spu2) << " " << pace_.discarded() << "\n";
    }

    void stop_audio() {
        ps2::set_audio_sink({});
        const auto use = ps2::audio_use();
        std::string s = "voces_iniciadas=" + std::to_string(use.key_ons) + " cortes_del_juego=" + std::to_string(use.starved) + " no_emulado=" + std::to_string(use.noise + use.pitch_modulation + use.sweeps);
        if (echo_) {
            const auto e = echo_->stats();
            const auto d = device_->stats();
            char text[256];
            std::snprintf(text, sizeof text, " segundos=%.1f vacios=%llu silencio_ms=%.1f recortes=%llu cola_ms=%.1f tarjeta_ms=%.1f correccion_ppm=%.0f..%.0f dispositivo=\"", static_cast<double>(e.out) / audio::kRate,
                          static_cast<unsigned long long>(e.underruns), static_cast<double>(e.silent) * 1000 / audio::kRate, static_cast<unsigned long long>(e.skips), e.queued * 1000 / audio::kRate, d.buffered_ms, (e.ratio_min - 1) * 1e6,
                          (e.ratio_max - 1) * 1e6);
            s += text + (d.device.empty() ? "ninguno" : d.device) + "\"";
        }
        result_.audio = std::move(s);
        device_.reset(), echo_.reset(), recorder_.reset();
    }

    bool native() const { return uses_native(config_); }
    bool native_vu1() const { return uses_native_vu1(config_); }

    launch::Goal prepare() {
        identity_ = identity(config_);
        const auto path = config_.card();
        std::error_code ec;
        const bool exists = std::filesystem::exists(path, ec);
        if (config_.start == Start::original) return {config_.start, config_.aspect, {}, 0, 0};  // el arranque original no se prepara: la tarjeta queda como esté
        if (!exists) util::write_atomic(path, memcard::Card::formatted().image(), util::Overwrite::no);
        return goal(memcard::Card::open(path), config_.start, config_.aspect, config_.hero_name, config_.log, config_.language);
    }

    static launch::Goal goal(const memcard::Card &card, Start start, std::optional<launch::Aspect> aspect, const std::string &name, std::optional<int> wanted, int language) {
        launch::Goal goal{start, aspect, {}, 0, language};
        if (start == Start::new_game) {
            const auto coded = launch::dq8_pal::encode_name(name, language);
            if (!coded) throw std::runtime_error("el juego no admite ese nombre");
            goal.name = *coded;
            int log = wanted ? *wanted - 1 : 0;
            if (!wanted)
                while (log < memcard::kDq8Logs && card.contains(memcard::dq8_save_name(log))) ++log;
            if (log >= memcard::kDq8Logs) throw std::runtime_error("los 30 diarios estan ocupados");
            if (card.contains(memcard::dq8_save_name(log))) throw std::runtime_error("el diario " + std::to_string(log + 1) + " ya tiene una partida y no se sobrescribe");
            goal.log = log;
        } else if (start == Start::load_game) {
            if (!wanted) throw std::runtime_error("falta el diario");
            goal.log = *wanted - 1;
            if (!card.contains(memcard::dq8_save_name(goal.log))) throw std::runtime_error("el diario " + std::to_string(*wanted) + " esta vacio");
        }
        return goal;
    }

    void pad(std::uint16_t buttons) {
        ps2::set_pad_buttons(buttons);
        if (buttons == pad_) return;
        pad_ = buttons;
        pad_log_ += std::to_string(ps2::frame_count()) + " " + std::to_string(buttons) + "\n";
    }

    void read_replay() {
        if (config_.pad_replay.empty()) return;
        const auto data = util::read_file(config_.pad_replay, 1u << 20);
        const char *p = reinterpret_cast<const char *>(data.data()), *end = p + data.size();
        while (p != end) {
            std::uint64_t at = 0;
            std::uint16_t buttons = 0;
            auto r = std::from_chars(p, end, at);
            if (r.ec == std::errc{} && r.ptr != end && *r.ptr == ' ') r = std::from_chars(r.ptr + 1, end, buttons);
            else r.ec = std::errc::invalid_argument;
            if (r.ec != std::errc{} || r.ptr == end || *r.ptr != '\n') throw std::runtime_error("la grabacion del mando no es valida");
            replay_[at] = buttons, p = r.ptr + 1;
        }
    }

    void note(const char *what, std::string detail) {
        std::fprintf(stderr, "[sesion] %llu %s: %s\n", static_cast<unsigned long long>(ps2::frame_count()), what, detail.c_str());
        result_.events.push_back({ps2::frame_count(), what, std::move(detail)});
    }

    void time_field(std::uint64_t field) {
        const auto t = std::chrono::steady_clock::now();
        std::string line = std::to_string(field) + " " + std::to_string(std::chrono::duration<double, std::milli>(t - last_field_).count());
        for (int i = 0; i < static_cast<int>(ps2::Subsystem::count); ++i) {
            const double ms = ps2::subsystem_ms(static_cast<ps2::Subsystem>(i));
            line += " " + std::to_string(ms - subsystems_[i]), subsystems_[i] = ms;
        }
        if (host_) {
            const auto c = host_->counters();
            const double now[] = {c.gs_ms, c.present_ms, c.gpu_ms, c.gpu_wait_ms, ps2::thread_waited_ms(0), ps2::vu_thread_idle_ms(), static_cast<double>(c.readback_pixels), static_cast<double>(c.presents), static_cast<double>(c.repeats)};
            for (std::size_t i = 0; i < std::size(now); ++i) line += " " + std::to_string(now[i] - host_seen_[i]), host_seen_[i] = now[i];
        }
        timings_ << line << "\n", last_field_ = t;
    }

    // La simulación va a 50 campos por segundo de reloj; la presentación, a 60 Hz en su hilo, no la frena ni la acelera.
    void vblank() {
        const std::uint64_t now = ps2::frame_count();
        if (!config_.timings.empty()) time_field(now);
        if (host_ && config_.graphics.threads > 1) behind_ += ps2::post_present(cadence_ ? 6 : 2) >= (cadence_ ? 6u : 2u);  // cuántos campos puede quedarse atrás el render; en Modo PC antes se renuncia a imágenes
        if (host_ && !host_->failure().empty() && result_.error.empty()) result_.error = host_->failure(), end(result_.error);
        // La que usa el juego ahora mismo, venga del menú o de la partida.
        if (host_) host_->set_wide(wide_ = launch::dq8_pal::TitleView({ps2::g_ram, 32u << 20}).aspect() == 1);
        if (!ending_.empty()) return wind_up(now);
        if (ledger_) run_whack(now);
        if (control_) turn_camera();
        step(now);
        measure_audio(now);
        if (player_) if (const auto m = player_->last(); m != movie_) movie_ = m, note("cinematica", m);
        if (!window_) return;
        if (!control_ && window_->close_requested()) end("ventana cerrada");
        if (pilot_.status() != launch::MenuPilot::Status::running && replay_.empty()) {
            auto p = window_->pad();
            if (control_) guide(p);
            pad(p.buttons);
            const std::uint8_t axes[4] = {p.right_x, p.right_y, p.left_x, p.left_y};
            for (int i = 0; i < 4; ++i) ps2::set_pad_axis(i, axes[i]);
        }
        if (control_) attend();
        if (config_.no_pacing || hurry_) return;
        if (player_) tell_generator();
        const std::uint64_t lost = pace_.discarded();
        while (!pace_.take(util::now_ns())) util::sleep_until_ns(pace_.next());
        if (cadence_) cadence_->pace(now, pace_.next() - 20'000'000, pace_.discarded() != lost);
        last_field_ = std::chrono::steady_clock::now();
    }

    // Con interfaz, Start es suyo: aquí solo llega cuando ella lo manda. Y lo que se pulsó en la pausa no cuenta hasta soltarlo.
    void guide(gfx::PadState &p) {
        constexpr std::uint16_t start = launch::kStart;
        p.buttons &= static_cast<std::uint16_t>(~start);
        if (drain_ && !p.buttons) drain_ = false;
        if (drain_) p.buttons = 0;
        if (control_->take_talk()) p.buttons |= start;
    }

    void attend() {
        control_->rumble = ps2::pad_rumble(0);
        if (host_) {
            const auto c = host_->counters();
            control_->images = c.presents - c.repeats;
        }
        const bool menus = pilot_.status() == launch::MenuPilot::Status::running;
        if (hurry_ && !menus) {  // los menús se recorren sin esperar al reloj y sin sonido, detrás de la interfaz; el juego, a su ritmo
            hurry_ = false, drain_ = true, pace_.start(util::now_ns());
            if (pilot_error_.empty()) control_->enter(Control::Phase::playing);
        }
        if ((control_->pause_wanted() || !pilot_error_.empty()) && !menus && !parking_ && !ps2::memcard_dirty()) parking_ = true, checkpoint([this] { park(); });
    }

    // En el punto seguro, con el juego detenido: atiende a la interfaz hasta que diga de seguir.
    void park() {
        parking_ = false;
        // Dentro de una interrupción o de una llamada del IOP no se puede capturar: se deja para el campo siguiente.
        if (util::Bytes probe; !parked_ && !ps2::save_state(probe) && ++park_tries_ < kCaptureAttempts) return;
        park_tries_ = 0, control_->rumble = 0;
        const auto from = util::now_ns();
        pace_.pause(from);
        if (!parked_) control_->show(look(true));
        control_->enter(parked_ ? Control::Phase::parked : Control::Phase::paused, std::exchange(pilot_error_, {}));
        for (;;) {
            const auto o = control_->wait();
            if (!o) break;
            Reply r;
            r.kind = o->kind, r.slot = o->slot;
            const bool leave = obey(*o, r);
            const bool lost = !result_.error.empty();
            if (leave) parked_ = false, drain_ = true;
            control_->reply(std::move(r));
            if (lost) return;
            if (leave) { control_->enter(left_ ? Control::Phase::busy : hurry_ ? Control::Phase::menus : Control::Phase::playing); break; }
            control_->enter(parked_ ? Control::Phase::parked : Control::Phase::paused);
        }
        if (device_ && volume_ != control_->volume) {
            volume_ = control_->volume;
            device_.reset(), device_ = std::make_unique<audio::Device>(*echo_, static_cast<float>(volume_) / 100.0f, config_.audio.record_output);
        }
        drain_ = true, pace_.resume(util::now_ns());
    }

    // Verdadero: el juego sigue. Falso: se queda en la pausa.
    bool obey(const Order &o, Reply &r) {
        try {
            switch (o.kind) {
            case Order::Kind::save:
                store(o.slot, o.overwrite, kCaptureAttempts), settle();
                r.ok = stored_, r.saved_at = saved_at_;
                if (!r.ok) r.error = result_.events.back().detail;
                return false;
            case Order::Kind::load:
                r.ok = load(o.slot);
                if (r.ok) calm_whack();
                else r.error = result_.events.back().detail;
                return r.ok;
            case Order::Kind::begin: {
                const auto g = goal(memcard::Card::parse(*ps2::memcard_image()), o.start, o.aspect, o.hero_name, o.log, control_->language);
                settle();
                if (control_->language) ps2::g_options.osd_language = control_->language;
                if (!ps2::load_state(boot_.data(), boot_.size())) throw std::runtime_error(result_.error = "el runtime no pudo volver al arranque");
                title_screen_ = -1, resumed_modified_ = false, playing_for_ = 0, waiting_since_ = 0, camera_.forget();
                if (whack_) whack_->touched(false), calm_whack();
                pilot_ = launch::MenuPilot(g), hurry_ = true;
                note("empezar", o.start == Start::new_game ? "aventura nueva" : o.start == Start::title ? "titulo" : "diario " + std::to_string(g.log + 1));
                return r.ok = true;
            }
            case Order::Kind::whack:
                r.ok = true;
                for (const auto &text : o.whack)
                    if (const auto why = whack_->apply(whack::parse_order(text))) r.ok = false, r.error = *why;
                    else note("whack", text);
                control_->show(look(false));
                return false;
            case Order::Kind::graphics:
                change_graphics(o.graphics);
                r.ok = true;
                return false;
            case Order::Kind::finish:
                left_ = true, ending_ = "salir";
                r.ok = true;
                if (!parked_) ps2::halt(ending_);
                return true;
            }
        } catch (const std::exception &e) { r.ok = false, r.error = e.what(); }
        return !result_.error.empty();
    }

    void calm_whack() {  // cada partida empieza sin trucos
        if (whack_ && whack_->cheats().any()) (void)whack_->cheats(whack::Cheats{}), note("whack", "trucos apagados al cambiar de partida");
    }

    Game look(bool picture) {
        const launch::dq8_pal::TitleView view({ps2::g_ram, 32u << 20});
        Game g = picture ? Game{} : control_->game();
        g.playing = whack_ && whack_->playing(), g.modified = whack_ && whack_->touched(), g.hooks = whack_ && whack_->hooks();
        g.hero = launch::dq8_pal::to_utf8(view.hero_name()), g.seconds = view.play_fields() / 50, g.area = view.area(), g.wide = view.aspect() == 1;
        if (whack_) g.values = whack_->values(), g.cheats = whack_->cheats();
        g.level = g.playing ? static_cast<int>(ps2::g_ram[whack::pal::kCharacter + whack::pal::kLevel]) + 1 : 0;
        if (picture && host_) {
            auto p = host_->picture();
            g.width = p.width, g.height = p.height, g.picture = std::move(p.pixels);
        }
        return g;
    }

    // El generador de cinemáticas, si hay uno acompañando, trabaja solo mientras estos números digan que sobra equipo.
    void tell_generator() {
        const auto now = util::now_ns();
        std::uint64_t troubles = pace_.discarded() + behind_ + (cadence_ ? cadence_->troubles() : 0);
        double sound = 1;
        if (echo_) {
            const auto e = echo_->stats();
            troubles += e.underruns + e.skips + device_->stats().late;
            sound = static_cast<double>(e.queued) * 1000 / audio::kRate / config_.audio.latency_ms;
        }
        playing_.field(now, (static_cast<double>(pace_.next()) - static_cast<double>(now)) / 1e6, troubles, sound, player_->watching(), wide_, player_->last());
    }

    // Pide terminar. No se para en seco: el juego puede tener una partida a medio escribir.
    void end(const std::string &why) {
        if (!ending_.empty()) return;
        ending_ = why, ending_since_ = ps2::frame_count();
        note("cierre", why + (ps2::memcard_dirty() ? "; el juego esta guardando y se le deja acabar" : ""));
    }

    // Capturar obliga al juego a esperar a que acabe el render: en Modo PC se le quita antes el trabajo que no es del juego.
    void checkpoint(std::function<void()> work) {
        if (cadence_) cadence_->urgent(true);
        ps2::request_checkpoint([this, work = std::move(work)] {
            work();
            if (cadence_) cadence_->urgent(false);
        });
    }

    // Con el mando suelto y sin esperar al reloj, sigue hasta que la tarjeta esté entera y la máquina, en un punto capturable.
    void wind_up(std::uint64_t now) {
        ps2::set_pad_buttons(0);
        for (int i = 0; i < 4; ++i) ps2::set_pad_axis(i, 0x80);
        if (ps2::memcard_dirty() && now - ending_since_ <= kCardPatience) return;
        if (!config_.suspend_on_exit || !result_.error.empty() || ++ending_tries_ > kCaptureAttempts) return ps2::halt(ending_);
        checkpoint([this] {
            if (util::Bytes state; ps2::save_state(state)) ps2::halt(ending_);
        });
    }

    void step(std::uint64_t now) {
        if (saving_.valid() && saving_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) settle();
        if (const auto it = replay_.find(now); it != replay_.end()) ps2::set_pad_buttons(it->second);
        if (pilot_.status() == launch::MenuPilot::Status::running) {
            pad(pilot_.tick(launch::dq8_pal::TitleView({ps2::g_ram, 32u << 20}), now));
            if (pilot_.status() != launch::MenuPilot::Status::running) {
                pad(0);
                note("piloto", (pilot_.status() == launch::MenuPilot::Status::done ? "hecho: " : "fallo: ") + pilot_.message());
                if (pilot_.status() == launch::MenuPilot::Status::failed && control_) pilot_error_ = pilot_.message();
                else if (pilot_.status() == launch::MenuPilot::Status::failed) result_.error = pilot_.message(), ps2::halt("el piloto no pudo completar los menus");
                else if (config_.stop_after_menus) ps2::halt("menus resueltos");
            }
        }
        if (next_change_ < config_.graphics_changes.size() && config_.graphics_changes[next_change_].vblank <= now) return checkpoint([this] {
            if (util::Bytes probe; !ps2::save_state(probe)) return;  // el campo siguiente
            const auto &wanted = config_.graphics_changes[next_change_++];
            launch::Graphics g = config_.graphics;
            g.api = wanted.api, g.scale_quarters = wanted.scale_quarters, g.experience = wanted.experience;
            change_graphics(g);
        });
        while (next_ < config_.states.size() && config_.states[next_].vblank <= now) pending_.push_back(config_.states[next_++]), waiting_since_ = now;
        if (retry_.attempt) {
            if (ps2::memcard_dirty()) return;
            const Retry r = std::exchange(retry_, {});
            checkpoint([this, r] { store(r.slot, config_.overwrite_states, r.attempt); });
            return;
        }
        if (pending_.empty()) {
            if (config_.trace_every && now % config_.trace_every == 0) checkpoint([this] { trace_ << section_hashes() << std::endl; });
            return;
        }
        // Ni se captura ni se restaura con una escritura de tarjeta a medias.
        if (ps2::memcard_dirty()) {
            if (now - waiting_since_ > kCardPatience) note("estado-fallido", "la tarjeta no deja de recibir escrituras"), pending_.erase(pending_.begin());
            return;
        }
        checkpoint([this, order = pending_.front()] { order.load ? (void)load(order.slot) : store(order.slot, config_.overwrite_states); });
        pending_.erase(pending_.begin()), waiting_since_ = now;
    }

    // Las dos siguientes solo se llaman en el punto seguro del runtime.
    // Aquí solo se copia la máquina. Comprimirla y escribirla lleva unos 90 ms, y en ese tiempo el juego se quedaría sin sonido.
    void store(const std::string &slot, bool overwrite, int attempt = 0) {
        settle();
        const auto start = std::chrono::steady_clock::now();
        util::Bytes state;
        if (!ps2::save_state(state)) {
            // Dentro de una interrupción o de una llamada del IOP no se puede capturar: se repite en el campo siguiente.
            if (attempt < kCaptureAttempts) retry_ = {slot, attempt + 1};
            else note("estado-fallido", slot + ": el runtime no pudo capturar el estado"), stored_ = false;
            return;
        }
        write_state(slot, overwrite, std::move(state), std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()) + " ms");
    }

    void write_state(const std::string &slot, bool overwrite, util::Bytes state, const std::string &paused) {
        const auto start = std::chrono::steady_clock::now();
        save::Info info;
        info.identity = identity_, info.card = save::print_card(ps2::memcard_image()), info.vblank = ps2::frame_count();
        info.console_clock = ps2::g_options.rtc, info.profile = config_.profile;
        saved_at_ = info.saved_at = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        if (whack_ && whack_->touched()) {
            try { ledger_->state(state_id(info)); } catch (const std::exception &e) { note("whack", std::string("sin marcar: ") + e.what()); }
        }
        const auto since = [start] { return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()) + " ms"; };
        saving_ = std::async(std::launch::async, [this, slot, overwrite, since, paused, info = std::move(info), state = std::move(state)]() -> Event {
            try {
                const auto file = save::pack(info, state);
                slots_.store(slot, file, overwrite);
                return {info.vblank, "estado-guardado", slot + ", " + std::to_string(file.size()) + " de " + std::to_string(state.size()) + " bytes, " + since() + ", el juego espero " + paused};
            } catch (const std::exception &e) { return {info.vblank, "estado-fallido", slot + ": " + e.what()}; }
        });
    }

    // Espera a que el último estado esté en el disco y anota el resultado. Antes de guardar otro, de cargar y de terminar.
    void settle() {
        if (!saving_.valid()) return;
        Event e = saving_.get();
        stored_ = e.what == "estado-guardado";
        std::fprintf(stderr, "[sesion] %llu %s: %s\n", static_cast<unsigned long long>(e.vblank), e.what.c_str(), e.detail.c_str());
        result_.events.push_back(std::move(e));
    }

    bool load(const std::string &slot) {
        settle();
        try {
            save::Info info;
            const auto state = save::unpack(slots_.read(slot), info);
            if (const auto why = save::refuse_reason(info, identity_, save::print_card(ps2::memcard_image()))) {
                note("estado-rechazado", slot + ": " + *why);
                return false;
            }
            if (ps2::g_options.rtc >= 0 && info.console_clock >= 0) ps2::g_options.rtc = info.console_clock;
            if (!ps2::load_state(state.data(), state.size())) {
                // El contenido estaba íntegro, así que esto es un defecto del runtime: la máquina puede estar a medias.
                result_.error = "el runtime no pudo restaurar el estado";
                ps2::halt(result_.error);
                note("estado-fallido", slot + ": " + result_.error);
                return false;
            }
            title_screen_ = -1, resumed_modified_ = whack::Ledger(config_.profile_dir()).state_marked(state_id(info));
            if (whack_) whack_->touched(resumed_modified_);
            camera_.forget();
            pilot_ = launch::MenuPilot(launch::Goal{});  // el estado trae su propia situación
            note("estado-cargado", slot + ", VBlank " + std::to_string(info.vblank));
            return true;
        } catch (const std::exception &e) {
            note("estado-rechazado", slot + ": " + e.what());
            return false;
        }
    }

    void finish() {
        settle();
        result_.vblank = ps2::frame_count();
        result_.vu1_translated = ps2::vu1_compiled_calls(), result_.vu1_interpreted = ps2::vu1_interpreted_calls();
        if (!config_.pad_record.empty()) util::write_atomic(config_.pad_record, {reinterpret_cast<const std::uint8_t *>(pad_log_.data()), pad_log_.size()}, util::Overwrite::yes);
        util::Bytes state;
        if (result_.error.empty() && ps2::save_state(state)) result_.state_hash = util::hex(save::hash128(state));
        std::string suspend_error;
        // Antes de volcar la tarjeta: así una suspensión nunca queda ligada a una escritura a medias sin saberlo.
        if (config_.suspend_on_exit && result_.error.empty()) {
            if (ps2::memcard_dirty()) suspend_error = "el juego estaba escribiendo en la tarjeta", note("estado-fallido", "suspension: " + suspend_error);
            else if (store("suspension", true, kCaptureAttempts), settle(); !stored_) suspend_error = result_.events.back().detail;
        }
        if (ps2::memcard_dirty()) {
            // Puede haber una partida a medias: la tarjeta que hay en el disco se conserva aparte.
            try {
                auto old = config_.card();
                old += ".anterior";
                util::write_atomic(old, util::read_file(config_.card(), 16u << 20), util::Overwrite::yes);
                note("tarjeta", "terminada mientras el juego podia estar escribiendo; la de antes queda en " + util::to_utf8(old.filename()));
            } catch (const std::exception &e) { note("tarjeta", std::string("no se pudo conservar la de antes: ") + e.what()); }
            ps2::flush_memcard();
        }
        if (result_.error.empty() && !suspend_error.empty()) result_.error = "no se pudo guardar la suspension: " + suspend_error;
        if (ps2::memcard_dirty()) result_.error = "ATENCION: no se pudo escribir la tarjeta y lo ultimo que guardo el juego no esta en el disco";
        if (pilot_.status() == launch::MenuPilot::Status::running) result_.error = "la sesion termino antes que los menus";
        result_.ok = result_.error.empty();
    }

    launch::LaunchConfig config_;            // propia: los gráficos pueden cambiar en marcha
    gfx::Window *window_;
    Control *control_;
    util::ProfileLock lock_;  // antes que nada que lea la tarjeta
    save::Identity identity_;
    save::Slots slots_;
    launch::MenuPilot pilot_;
    Result result_;
    std::size_t next_ = 0, next_change_ = 0;
    std::vector<launch::StateOrder> pending_;
    std::uint64_t waiting_since_ = 0;
    std::future<Event> saving_;  // el estado que se está escribiendo
    bool stored_ = false;        // si el último llegó al disco
    std::string ending_;  // por qué se termina; vacío mientras se juega
    std::uint64_t ending_since_ = 0;
    int ending_tries_ = 0;
    struct Retry { std::string slot; int attempt = 0; } retry_;
    std::map<std::uint64_t, std::uint16_t> replay_;
    std::uint16_t pad_ = 0;
    std::string pad_log_;
    std::ofstream trace_, timings_;
    std::chrono::steady_clock::time_point last_field_ = std::chrono::steady_clock::now();
    double host_seen_[9]{};
    clock::SimulationClock pace_{clock::kPalFields, 1};  // un campo tardío no se recupera corriendo más
    double subsystems_[static_cast<int>(ps2::Subsystem::count)]{};
    std::ofstream measures_;
    std::unique_ptr<audio::WavWriter<std::int16_t>> recorder_;
    std::unique_ptr<audio::EchoStream> echo_;
    std::unique_ptr<audio::Device> device_;  // después de la cola: se para antes de destruirla
    std::string movie_;                      // la última cinemática que ha leído el juego
    std::uint64_t behind_ = 0;               // campos en los que hubo que esperar al render
    zing::Playing playing_;                 // el generador de cinemáticas lo mira: sin acompañar, espera a que se cierre el juego
    bool wide_ = false;  // el juego está en 16:9
    std::optional<whack::Ledger> ledger_;  // los dos a la vez, o ninguno
    std::optional<whack::Whack> whack_;
    whack::Logs logs_;                       // los diarios que hay en la tarjeta
    std::vector<whack::Order> whack_waiting_;
    int title_screen_ = -1, title_log_ = 0;  // lo último que se vio en el título; -1: ya no se está en él
    std::uint64_t playing_for_ = 0;
    launch::dq8_pal::CameraChoice camera_;
    bool resumed_modified_ = false;
    // Con interfaz
    util::Bytes boot_;                       // la máquina antes de la primera instrucción: de aquí sale cada partida
    bool parked_ = false, parking_ = false, hurry_ = false, drain_ = false, left_ = false;
    int park_tries_ = 0, volume_ = config_.audio.volume;
    std::int64_t saved_at_ = 0;
    std::string pilot_error_;
    std::unique_ptr<zing::Player> player_;  // antes que el anfitrión, que la usa
    std::atomic<bool> never_{false};
    std::unique_ptr<gfx::GsHost> host_;
    std::unique_ptr<cadence::Cadence> cadence_;  // el último: usa el anfitrión, y sus hilos se paran antes de destruir el resto
};

}

save::Identity identity(const launch::LaunchConfig &c) {
    save::Identity id;
    id.elf = util::sha256(util::read_file(c.elf, 64u << 20));
    if (util::hex(id.elf) != launch::dq8_pal::kElfSha256) throw std::runtime_error("el ejecutable no es el de SLES-53974; solo se admite la edicion PAL");
    id.runtime = std::string(ALCHEMY_RUNTIME_ID) + (uses_native(c) ? std::string("+ee-") + ee::fingerprint() : "+interprete") + (uses_native_vu1(c) ? std::string("+vu1-") + ee::vu1_fingerprint() : "") + (c.graphics.hardware ? "+gs-hw1" : "");
    id.state_version = ps2::state_version();
    return id;
}

Result run(const launch::LaunchConfig &config, gfx::Window *window, Control *control) {
    Result r;
    try {
        r = Session(config, window, control).run();
    } catch (const std::exception &e) { r = {}, r.error = e.what(); }
    if (control) control->enter(Control::Phase::ended, r.error);
    return r;
}

}
