// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// La partida desde el lanzador: aventura nueva, continuar, cargar, pausa, guardar y salir. El juego corre en su hilo y aquí solo se le pide.
#include "launch/dq8_pal.hpp"
#include "launcher/app.hpp"
#include "launcher/process.hpp"
#include "util/sleep.hpp"

#include <algorithm>
#include <ctime>

#define NOMINMAX
#include <windows.h>

namespace alchemy::launcher {
using session::Control;
using session::Order;
using Phase = Control::Phase;

namespace {
std::string clock_text(std::int64_t s) {
    char t[24];
    std::snprintf(t, sizeof t, "%lld:%02lld", static_cast<long long>(s / 3600), static_cast<long long>(s / 60 % 60));
    return t;
}
constexpr const char *kSuspension = "suspension";
}

launch::LaunchConfig App::game_config() const {
    const Settings &s = settings_;
    launch::LaunchConfig c;
    c.elf = places_.elf(), c.disc = std::filesystem::absolute(disc_file());
    c.profiles = args_.data / "partidas", c.profile = args_.profile;
    c.start = launch::Start::title, c.language = console_language(language());
    auto &g = c.graphics;
    g.window = g.hardware = true, g.api = s.api, g.scale_quarters = static_cast<std::uint32_t>(s.scale * 4), g.filter = s.filter, g.vsync = s.vsync, g.hd_text = s.hd_text;
    g.experience = s.enhanced ? launch::Experience::pc : launch::Experience::original, g.fps = static_cast<unsigned>(s.fps);
    g.shader_cache = args_.data / "cache" / "shaders", g.prepare_shaders = true;
    g.movies.height = s.movies, g.movies.fps = s.movies_fps, g.movies.folder = args_.data / "cinematicas";
    static constexpr const char *profiles[] = {"", "eco", "equilibrado", "turbo"};
    SYSTEM_POWER_STATUS power{};
    const bool battery = GetSystemPowerStatus(&power) && power.ACLineStatus == 0;
    if (s.movies && (!battery || s.on_battery)) g.movies.background = profiles[s.background], g.movies.on_battery = s.on_battery;
    c.audio.volume = s.volume;
    return c;
}

// ---- La sesión ----

void App::play_title() {
    read_saves();
    Order o;
    o.kind = Order::Kind::begin, o.start = launch::Start::title;
    // Como en una aventura nueva: con partidas en la tarjeta, el juego aplica el formato de ellas.
    if (std::none_of(entries_.begin(), entries_.end(), [](const auto &e) { return e.church; })) o.aspect = settings_.wide ? launch::Aspect::wide_16_9 : launch::Aspect::normal_4_3;
    begin(std::move(o));
}

void App::order(Order o) {
    waiting_ = std::move(o);
    if (control_) return;
    config_ = game_config();
    control_ = std::make_unique<Control>();
    game_thread_ = std::thread([this] { result_ = session::run(config_, &window_, control_.get()); });
}

void App::begin(Order o) {
    if (control_ && control_->phase() == Phase::ended) return reopen({});
    if (auto g = new_graphics()) return from_pause_ = in_game(), apply_graphics(std::move(*g), [this, o = std::move(o)] { begin(o); });
    zing_.cancel();  // jugando, solo la preparación que se aparta cuando el juego la necesita
    from_pause_ = in_game();
    if (control_) control_->volume = settings_.volume, control_->language = console_language(language()), control_->camera = camera();
    order(std::move(o));
    if (!control_->language) control_->volume = settings_.volume, control_->language = console_language(language()), control_->camera = camera();
    stage_ = Stage::loading, cover_at_ = now(), pages_.clear();
    music_.fade_out(theme_.music_out);
}

// Lo que falta por preparar antes de empezar. Con todo en la caché acaba enseguida, y entonces no se enseña nada.
bool App::preparing(Progress &g) {
    const std::uint32_t all = control_ ? control_->shaders_total.load() : 0, done = control_ ? control_->shaders.load() : 0;
    if (stage_ != Stage::loading || done >= all || control_->skip_shaders) return shaders_at_ = 0, false;
    if (!shaders_at_) shaders_at_ = now();
    g = {static_cast<double>(done) / all, tr(Text::s_shaders), tr(Text::s_shaders_help, std::to_string(done), std::to_string(all))};
    return now() - shaders_at_ > 0.6;
}

std::optional<launch::Graphics> App::new_graphics() const {
    if (!control_) return {};
    const launch::Graphics want = game_config().graphics;
    launch::Graphics g = config_.graphics;  // las cinemáticas se eligen al abrir
    g.api = want.api, g.scale_quarters = want.scale_quarters, g.filter = want.filter, g.vsync = want.vsync, g.hd_text = want.hd_text, g.experience = want.experience, g.fps = want.fps;
    const launch::Graphics &now = config_.graphics;
    const bool same = g.api == now.api && g.scale_quarters == now.scale_quarters && g.filter == now.filter && g.vsync == now.vsync && g.hd_text == now.hd_text && g.experience == now.experience &&
                      (g.fps == now.fps || g.experience == launch::Experience::original);
    return same ? std::nullopt : std::optional(g);
}

// Con el juego en pausa: la sesión rehace la parte gráfica y lo deja donde estaba. Después sigue lo que se iba a hacer.
void App::apply_graphics(launch::Graphics g, std::function<void()> then) {
    wanted_ = g, then_ = std::move(then);
    control_->shaders_total = 0, control_->shaders = 0;
    // Quien ya saltó la preparación no la vuelve a ver por algo que no pide otros sombreadores.
    if (g.api != config_.graphics.api || g.scale_quarters != config_.graphics.scale_quarters) control_->skip_shaders = false;
    Order o;
    o.kind = Order::Kind::graphics, o.graphics = std::move(g);
    control_->send(std::move(o));
    stage_ = Stage::loading, cover_at_ = now(), pages_.clear();
}

int App::camera() const {
    using Choice = launch::dq8_pal::CameraChoice;
    return settings_.camera_chosen ? (settings_.camera_x ? Choice::kHorizontal : 0) | (settings_.camera_y ? Choice::kVertical : 0) : Choice::kUnset;
}

void App::tick_game() {
    if (!control_) return;
    using Choice = launch::dq8_pal::CameraChoice;
    if (const int c = control_->camera; c != camera() && c != Choice::kUnset)  // cambiada en el menú del propio juego
        change([&] { settings_.camera_x = c & Choice::kHorizontal, settings_.camera_y = c & Choice::kVertical, settings_.camera_chosen = true; });
    const Phase phase = control_->phase();
    if (waiting_ && (phase == Phase::parked || phase == Phase::paused)) return control_->send(*std::exchange(waiting_, std::nullopt));
    if (const auto r = control_->take_reply()) return answered(*r);
    if (phase == Phase::ended && stage_ != Stage::menu) {
        stage_ = Stage::menu, canvas_.show(true), pages_.clear(), main_menu();
        return reopen(control_->failure());
    }
    if (waiting_ || phase == Phase::busy) return;
    if (then_ && (phase == Phase::parked || phase == Phase::paused)) return std::exchange(then_, nullptr)();
    if (stage_ == Stage::loading && phase == Phase::playing && now() - cover_at_ > 0.8) {
        stage_ = Stage::playing, cover_end_ = now(), start_used_ = start_held_ = true;
        if (!settings_.welcomed) {
            const std::string button = icons() == Icons::xbox ? "Menu (≡)" : icons() == Icons::playstation ? "Options" : icons() == Icons::nintendo ? "+" : "Esc";
            notice_ = tr(Text::z_welcome, button), welcome_until_ = now() + 12;
            settings_.welcomed = true;
            try { settings_.save(config_file()); } catch (const std::exception &e) { note(e.what()); }
        }
    } else if (stage_ == Stage::loading && phase == Phase::paused) {  // el piloto no ha podido con los menús
        stage_ = Stage::menu, enter_menu();
        message(tr(Text::problem), {tr(Text::z_menus_failed), control_->failure()});
    } else if (stage_ == Stage::playing && phase == Phase::paused) {
        window_.vibrate(0), rumble_ = 0;
        game_ = control_->game(), stage_ = Stage::paused, canvas_.show(true);
        pages_.clear(), pause_menu();
        if (std::exchange(asked_close_, false)) leave(false);
    }
}

void App::answered(const session::Reply &r) {
    using Kind = Order::Kind;
    game_ = control_->game().picture.empty() ? game_ : control_->game();
    if (r.kind == Kind::save) {
        if (!r.ok) after_save_ = After::nothing, message(tr(Text::problem), {tr(Text::p_failed), r.error});
        else {
            saves_.describe(r.slot, r.saved_at, game_);
            for (auto it = pictures_.begin(); it != pictures_.end();) it = it->first.starts_with(r.slot + "|") ? (canvas_.drop(it->second), pictures_.erase(it)) : std::next(it);
            read_saves();
            switch (std::exchange(after_save_, After::nothing)) {
            case After::quit: return quit();
            case After::menu: stage_ = Stage::menu, menu_at_ = 0; return enter_menu();
            default: notice_ = tr(Text::p_saved), notice_at_ = now(); return refresh();
            }
        }
    } else if (r.kind == Kind::graphics) {
        if (r.ok) return void(config_.graphics = wanted_);  // y tick_game sigue con lo que se iba a hacer
        // Se sigue con los de antes, que son los que hay: las opciones tienen que decir lo mismo.
        then_ = nullptr;
        const launch::Graphics &g = config_.graphics;
        change([&] {
            settings_.api = g.api, settings_.scale = static_cast<int>(g.scale_quarters / 4), settings_.filter = g.filter, settings_.vsync = g.vsync, settings_.hd_text = g.hd_text;
            settings_.enhanced = g.experience == launch::Experience::pc, settings_.fps = static_cast<int>(g.fps);
        });
        stage_ = from_pause_ ? Stage::paused : Stage::menu, pages_.clear();
        from_pause_ ? pause_menu() : enter_menu();
        message(tr(Text::problem), {tr(Text::z_graphics_failed), r.error});
    } else if (r.kind == Kind::whack) {
        refresh();
        if (!r.ok) message(tr(Text::z_cheats), {tr(Text::w_refused), r.error});
    } else if (!r.ok) {  // empezar o cargar: se vuelve a donde se estaba
        stage_ = from_pause_ ? Stage::paused : Stage::menu;
        if (from_pause_) pages_.clear(), pause_menu();
        else enter_menu();
        message(tr(Text::problem), {tr(Text::p_load_failed), r.error});
    }
}

void App::reopen(const std::string &why) {
    Page p;
    p.look = Page::Look::dialog, p.title = tr(Text::problem), p.body = {tr(Text::z_ended)};
    if (!why.empty()) p.body.push_back(why);
    Item again(tr(Text::z_reopen)), no(tr(Text::m_quit));
    again.go = [this] { restart(); }, no.go = [this] { quit(); };
    p.items = {again, no}, p.back = [this] { quit(); };
    push(std::move(p));
}

void App::end_game() {
    if (!game_thread_.joinable()) return;
    control_->skip_shaders = true;
    waiting_.reset(), window_.vibrate(0);
    const double from = now();
    for (;;) {
        const Phase p = control_->phase();
        if (p == Phase::ended) break;
        if (p == Phase::parked || p == Phase::paused) { Order o; o.kind = Order::Kind::finish; control_->send(o); }
        else if (p == Phase::playing || p == Phase::menus) control_->ask_pause();
        window_.poll(10);
        if (now() - from > 90) std::fprintf(stderr, "[lanzador] el juego no termina\n"), std::_Exit(1);
    }
    game_thread_.join();
    for (const auto &e : result_.events) std::printf("evento vblank=%llu %s \"%s\"\n", static_cast<unsigned long long>(e.vblank), e.what.c_str(), e.detail.c_str());
    std::printf("graficos=%s\naudio=%s\nmotor=%s\nresultado=%s error=\"%s\"\n", result_.graphics.c_str(), result_.audio.c_str(), result_.engine.c_str(), result_.ok ? "ok" : "error", result_.error.c_str());
}

// ---- Mientras se juega ----

void App::play_input() {
    const double at = now();
    bool escape = false;
    for (const auto &e : window_.take_input()) if (e.kind == gfx::Input::Kind::key && e.code == VK_ESCAPE && !e.repeat) escape = true;
    if (window_.close_requested()) window_.forget_close(), asked_close_ = escape = true;
    const auto pad = window_.pad();
    pad_last_ = window_.pad(false).buttons ? true : pad.buttons ? false : pad_last_;
    const bool start = pad.buttons & 8;
    if (start && !start_held_) start_down_ = at, start_used_ = false;
    if (settings_.classic_start) {
        if (start && !start_used_ && at - start_down_ > 0.45) start_used_ = escape = true;
        if (!start && start_held_ && !start_used_) control_->talk();
    } else if (start && !start_used_) start_used_ = escape = true;
    start_held_ = start;
    if (escape) control_->ask_pause();
    if (const std::uint16_t r = settings_.vibration ? control_->rumble.load() : std::uint16_t{0}; r != rumble_) window_.vibrate(rumble_ = r);
    overlay(at);
}

// Encima del juego solo se dibuja lo imprescindible: la cortina al empezar, el aviso de bienvenida y los FPS. Sin nada que enseñar, la capa se retira.
void App::overlay(double at) {
    const double cover = 1 - (at - cover_end_) / 0.4, welcome = std::min((at - cover_end_ - 0.5) / 0.4, (welcome_until_ - at) / 0.5);
    const bool moving = cover > 0 || (at < welcome_until_ && welcome > 0);
    if (!moving && !settings_.show_fps) return canvas_.show(false);
    if (at - overlay_at_ < (moving ? 0.016 : 0.5)) return;
    if (at - fps_at_ >= 0.5) {
        const auto images = control_->images.load();
        char t[24];
        std::snprintf(t, sizeof t, "%.0f FPS", static_cast<double>(images - std::min(fps_from_, images)) / (at - fps_at_));
        if (fps_at_ > 0) fps_text_ = t;
        fps_at_ = at, fps_from_ = images;
    }
    overlay_at_ = at;
    const int w = static_cast<int>(window_.width()), h = static_cast<int>(window_.height());
    canvas_.show(true);
    if (!canvas_.begin(w, h, {0, 0, 0, 0})) return;
    ui_.size(w, h);
    if (cover > 0) {
        const float a = static_cast<float>(std::min(cover, 1.0));
        canvas_.opacity(a), canvas_.fill(0, 0, static_cast<float>(w), static_cast<float>(h), {0, 0, 0, 1}), canvas_.draw_backdrop(turns_), canvas_.fill(0, 0, static_cast<float>(w), static_cast<float>(h), theme_.veil);
        ui_.picture_logo(logo_, a, 0.45f);
    }
    if (at < welcome_until_) ui_.notice(notice_, std::clamp(welcome, 0.0, 1.0));
    canvas_.opacity(1);
    if (settings_.show_fps) ui_.fps(fps_text_);
    canvas_.end(false);
}

// ---- Pausa ----

void App::back_to_game(bool talk) {
    if (auto g = new_graphics()) return from_pause_ = true, apply_graphics(std::move(*g), [this, talk] { back_to_game(talk); });
    control_->volume = settings_.volume;
    control_->resume(talk);
    stage_ = Stage::playing, cover_end_ = welcome_until_ = 0, start_used_ = start_held_ = true, fps_at_ = 0, pages_.clear(), canvas_.show(false);
}

void App::pause_menu() {
    Page p;
    p.look = Page::Look::menu;
    const auto resume = [this](bool talk) { back_to_game(talk); };
    p.fill = [this, resume](Page &q) {
        const auto add = [&](Text t, const char *help, std::function<void()> go, bool needs_game = false) {
            Item i(tr(t), help);
            i.go = std::move(go);
            if (needs_game && !game_.playing) i.why = tr(Text::z_not_now);
            q.items.push_back(i);
        };
        add(Text::m_continue, "", [resume] { resume(false); });
        add(Text::z_talk, tr(Text::z_talk_help), [resume] { resume(true); }, true);
        add(Text::z_records, "", [this] { records(); }, true);
        add(Text::z_save, tr(Text::z_save_help), [this] { save_page(); }, true);
        add(Text::m_load, tr(Text::help_load), [this] { load_page(); });
        add(Text::m_options, tr(Text::help_options), [this] { options(); });
        add(Text::z_cheats, "", [this] { cheats(); }, true);
        add(Text::z_menu, "", [this] { leave(true); });
        add(Text::z_quit, "", [this] { leave(false); });
    };
    p.back = [resume] { resume(false); };
    push(std::move(p));
}

// Al salir o volver al menú con una partida delante: guardar, no guardar o quedarse.
void App::leave(bool to_menu) {
    const auto go = [this, to_menu] {
        if (!to_menu) return quit();
        stage_ = Stage::menu, menu_at_ = 0, enter_menu();
    };
    if (!game_.playing) return go();
    Page p;
    p.look = Page::Look::dialog, p.title = tr(to_menu ? Text::z_menu : Text::z_quit), p.body = {tr(Text::p_lose)};
    Item save(tr(to_menu ? Text::z_save_menu : Text::z_save_quit)), only(tr(to_menu ? Text::z_only_menu : Text::z_only_quit)), stay(tr(Text::z_stay));
    save.go = [this, to_menu] {
        after_save_ = to_menu ? After::menu : After::quit;
        Order o;
        o.kind = Order::Kind::save, o.slot = kSuspension, o.overwrite = true;
        order(std::move(o));
    };
    only.go = go, only.danger = true, stay.go = [this] { pop(); };
    p.items = {save, only, stay};
    push(std::move(p));
}

void App::records() {
    Page p;
    p.width = 900;
    p.fill = [this](Page &q) {
        q.title = game_.hero.empty() ? tr(Text::z_records) : game_.hero;
        const auto add = [&](const std::string &label, const std::string &value) { Item i(label); i.value = value; q.items.push_back(i); };
        const auto value = [&](const std::string &key) -> std::optional<std::int64_t> { for (const auto &[k, v] : game_.values) if (k == key) return v; return {}; };
        add(tr(Text::r_level), std::to_string(game_.level)), add(tr(Text::r_time), clock_text(game_.seconds));
        if (const auto v = value("oro")) add(tr(Text::r_gold), std::to_string(*v));
        if (const auto v = value("fichas")) add(tr(Text::r_tokens), std::to_string(*v));
        if (const auto v = value("exp.heroe")) add(tr(Text::r_experience), std::to_string(*v));
        if (game_.modified) q.items.front().help = tr(Text::p_modified);
    };
    push(std::move(p));
}

// ---- Partidas ----

void App::read_saves() {
    if (!identity_) try { identity_ = session::identity(game_config()); } catch (const std::exception &e) { return note(e.what()); }
    entries_ = saves_.read(*identity_);
}

std::string App::moment(std::int64_t when) const {
    const std::time_t t = static_cast<std::time_t>(when);
    std::tm d{};
    if (!when || localtime_s(&d, &t)) return {};
    static constexpr const wchar_t *locales[] = {L"es-ES", L"en-GB", L"fr-FR", L"de-DE", L"it-IT"};
    SYSTEMTIME s{};
    s.wYear = static_cast<WORD>(d.tm_year + 1900), s.wMonth = static_cast<WORD>(d.tm_mon + 1), s.wDay = static_cast<WORD>(d.tm_mday), s.wHour = static_cast<WORD>(d.tm_hour), s.wMinute = static_cast<WORD>(d.tm_min);
    wchar_t day[64] = L"", hour[64] = L"";
    GetDateFormatEx(locales[static_cast<int>(language())], DATE_SHORTDATE, &s, nullptr, day, 64, nullptr), GetTimeFormatEx(locales[static_cast<int>(language())], TIME_NOSECONDS, &s, nullptr, hour, 64);
    return util::to_utf8(std::filesystem::path(std::wstring(day) + L" " + hour));
}

Item App::save_item(const SaveEntry &e) {
    Item i(e.hero.empty() ? tr(Text::p_unnamed) : e.hero);
    if (e.level) i.detail = tr(Text::p_level, std::to_string(e.level)) + " · " + clock_text(e.seconds) + " · ";
    i.detail += moment(e.when);
    i.value = tr(e.church ? Text::p_church : e.slot == kSuspension ? Text::p_exit : Text::p_quick);
    if (e.church) i.value += " " + std::to_string(e.log);
    else if (e.slot != kSuspension && e.slot != "rapido") i.value += " " + e.slot;
    if (e.refusal != SaveEntry::Refusal::none) i.note = tr(Text::p_not_compatible);
    else if (e.modified) i.note = tr(Text::p_modified);
    if (!e.picture.empty()) {
        const std::string key = e.slot + "|" + std::to_string(e.when);
        const auto it = pictures_.find(key);
        i.picture = it != pictures_.end() ? it->second : pictures_[key] = canvas_.load(e.picture);
    }
    return i;
}

void App::load_page() {
    read_saves();
    Page p;
    p.look = Page::Look::saves;
    p.fill = [this](Page &q) {
        q.title = tr(Text::m_load);
        for (const auto &e : entries_) {
            Item i = save_item(e);
            i.go = [this, e] { load_entry(e); };
            q.items.push_back(i);
        }
        if (q.items.empty()) q.items.emplace_back(tr(Text::why_no_saves));
    };
    push(std::move(p));
}

void App::load_entry(const SaveEntry &e) {
    if (e.refusal != SaveEntry::Refusal::none) {  // se explica y, si la hay, se ofrece la de la iglesia. No se borra nada
        static constexpr Text why[] = {Text::problem, Text::p_r_version, Text::p_r_later, Text::p_r_damaged};
        std::vector<std::string> body{tr(why[static_cast<int>(e.refusal)])};
        const auto church = std::find_if(entries_.begin(), entries_.end(), [](const auto &c) { return c.church && c.refusal == SaveEntry::Refusal::none; });
        if (church == entries_.end()) return message(tr(Text::p_not_compatible), body);
        body.push_back(tr(Text::p_offer_church, church->hero + ", " + tr(Text::p_level, std::to_string(church->level)) + ", " + moment(church->when)));
        return ask(tr(Text::p_not_compatible), body, tr(Text::p_load_church), [this, c = *church] { load_entry(c); });
    }
    if (in_game() && game_.playing) return ask(tr(Text::m_load), {tr(Text::p_lose)}, tr(Text::m_load), [this, e] { start_entry(e); });
    start_entry(e);
}

void App::start_entry(const SaveEntry &e) {
    Order o;
    if (e.church) o.kind = Order::Kind::begin, o.start = launch::Start::load_game, o.log = e.log;
    else o.kind = Order::Kind::load, o.slot = e.slot;
    begin(std::move(o));
}

void App::continue_last() {
    read_saves();
    for (const auto &e : entries_) if (e.refusal == SaveEntry::Refusal::none) return start_entry(e);
}

void App::save_page() {
    read_saves();
    Page p;
    p.look = Page::Look::saves;
    p.fill = [this](Page &q) {
        q.title = tr(Text::z_save);
        const auto save = [this](const std::string &slot, bool overwrite) {
            Order o;
            o.kind = Order::Kind::save, o.slot = slot, o.overwrite = overwrite;
            order(std::move(o));
        };
        Item fresh(tr(Text::p_new));
        const std::string slot = saves_.free_slot();
        fresh.detail = game_.hero + " · " + tr(Text::p_level, std::to_string(game_.level)) + " · " + clock_text(game_.seconds);
        if (slot.empty()) fresh.why = tr(Text::p_full);
        fresh.go = [save, slot] { save(slot, false); };
        q.items.push_back(fresh);
        for (const auto &e : entries_) {
            if (e.church || e.slot == kSuspension) continue;  // las de la iglesia las guarda el juego
            Item i = save_item(e);
            i.go = [this, save, slot = e.slot] { ask(tr(Text::z_save), {tr(Text::p_overwrite)}, tr(Text::yes), [save, slot] { save(slot, true); }, tr(Text::no)); };
            q.items.push_back(i);
        }
    };
    push(std::move(p));
}

// ---- Aventura nueva ----

void App::new_adventure() {
    read_saves();
    Page p;
    p.width = 1000;
    p.fill = [this](Page &q) {
        q.title = tr(Text::m_new);
        const SaveEntry *church = nullptr;
        int logs = 0;
        for (const auto &e : entries_) if (e.church) church = &e, ++logs;
        Item name(tr(Text::n_name), tr(Text::n_name_help));
        name.value = name_.empty() ? "…" : name_, name.go = [this] { type_name(); };
        Item lang(tr(Text::n_language), tr(Text::g_language_help));
        lang.value = language_name(language());
        lang.change = [this](int by) { change([&] { settings_.language = static_cast<Language>((static_cast<int>(language()) + by + kLanguages) % kLanguages), args_.language.reset(), apply_language(); }); };
        Item wide(tr(Text::v_aspect), tr(Text::v_aspect_help));
        const bool is_wide = church ? church->wide : settings_.wide;
        wide.value = is_wide ? "16:9" : "4:3";
        wide.change = [this](int) { change([&] { settings_.wide = !settings_.wide; }); };
        if (church) wide.why = tr(Text::v_aspect_why, wide.value);
        Item mode(tr(Text::g_mode), tr(Text::g_mode_help));
        mode.value = tr(settings_.enhanced ? Text::g_mode_enhanced : Text::g_mode_original);
        mode.change = [this](int) { change([&] { settings_.enhanced = !settings_.enhanced; }); };
        Item go(tr(Text::n_start));
        if (!name_.empty() && !launch::dq8_pal::encode_name(name_, console_language(language()))) go.why = tr(Text::n_name_bad);  // Ç y Õ dependen del idioma
        if (name_.empty()) go.why = tr(Text::n_no_name);
        if (logs >= 30) go.why = tr(Text::n_full);
        go.go = [this, church = church != nullptr] {
            Order o;
            o.kind = Order::Kind::begin, o.start = launch::Start::new_game, o.hero_name = name_;
            if (!church) o.aspect = settings_.wide ? launch::Aspect::wide_16_9 : launch::Aspect::normal_4_3;  // con partidas, el juego aplica el de ellas
            begin(std::move(o));
        };
        q.items.insert(q.items.end(), {name, lang, wide, mode, go});
    };
    push(std::move(p));
}

void App::type_name() {
    Page p;
    p.look = Page::Look::keyboard, p.title = tr(Text::n_name), p.width = 1060;
    p.keyboard.text = name_, p.keyboard.most = launch::dq8_pal::kMaxName;
    const auto rows = [this](Keyboard &k) {  // solo lo que ofrece el teclado del juego
        k.rows.clear();
        for (const char *row : upper_ ? std::initializer_list<const char *>{"ABCDEFGHIJKLM", "NOPQRSTUVWXYZ", "ÁÀÂÄÇÉÈÊËÍÌÎÏ", "ÑÓÒÔÖÕÚÙÛÜŒ", "0123456789-'.!?"} : std::initializer_list<const char *>{"abcdefghijklm", "nopqrstuvwxyz", "áàâäçéèêëíìîï", "ñóòôöúùûüœß", "0123456789-'.!?"}) {
            std::vector<std::string> keys;
            for (const char *c = row; *c;) {
                const std::string key(c, static_cast<unsigned char>(*c) >= 0x80 ? 2 : 1);
                c += key.size();
                if (launch::dq8_pal::encode_name(key, console_language(language()))) keys.push_back(key);
            }
            if (!keys.empty()) k.rows.push_back(std::move(keys));
        }
        k.y = std::min(k.y, static_cast<int>(k.rows.size()) - 1), k.x = std::min(k.x, static_cast<int>(k.rows[static_cast<std::size_t>(k.y)].size()) - 1);
    };
    upper_ = name_.empty();
    rows(p.keyboard);
    p.on_nav = [this, rows](Nav n) {
        if (n == Nav::extra) return upper_ = !upper_, rows(pages_.back()->keyboard), true;
        if (n == Nav::accept && upper_ && pages_.back()->keyboard.text.empty()) {  // tras la inicial, minúsculas
            Keyboard &k = pages_.back()->keyboard;
            k.text = k.rows[static_cast<std::size_t>(k.y)][static_cast<std::size_t>(k.x)], upper_ = false, rows(k);
            return true;
        }
        return false;
    };
    p.done = [this](const std::string &text) {
        if (!launch::dq8_pal::encode_name(text, console_language(language()))) return message(tr(Text::n_name), {tr(Text::n_name_bad)});
        name_ = text;
        pop();
        pages_.back()->cursor = static_cast<int>(pages_.back()->items.size()) - 1;
    };
    push(std::move(p));
}

}
