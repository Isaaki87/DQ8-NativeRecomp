// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Instalación: aviso legal, disco del usuario y Alchemy Builder.
#include "ee/native_code.hpp"
#include "launcher/app.hpp"
#include "launcher/process.hpp"

#include <algorithm>

#define NOMINMAX
#include <windows.h>
#include <commdlg.h>

namespace alchemy::launcher {
namespace {
std::vector<std::string> legal_text() { return {tr(Text::l_1), "", tr(Text::l_2), "", tr(Text::l_3), "", tr(Text::l_4)}; }
const char *step_text(Builder::Step s) {
    static constexpr Text names[] = {Text::b_check, Text::b_extract, Text::b_translate, Text::b_compile, Text::b_link, Text::b_verify};
    return tr(names[static_cast<int>(s)]);
}
const char *failure_text(Builder::Failure f) {
    static constexpr Text why[] = {Text::b_ask, Text::b_f_cancelled, Text::b_f_kit, Text::b_f_space, Text::d_damaged, Text::b_f_translate, Text::b_f_compile, Text::b_f_replace, Text::b_f_verify};
    return tr(why[static_cast<int>(f)]);
}
}

bool App::prepared() const { return ee::available() && ee::vu1_available(); }

void App::enter_menu() {
    if (std::exchange(args_.play, false) && disc_ == DiscCheck::ok && prepared()) return play_title();  // si falta algo, el menú dice qué
    if (disc_ == DiscCheck::ok && settings_.menu_music) music_.play(disc_file(), theme_.music, theme_.music_in);
    main_menu();
}

// Antes de nada que toque el disco, también si ya se ha encontrado. Aceptado una vez, no se repite.
void App::legal() {
    pages_.clear();
    Page p;
    p.look = Page::Look::dialog, p.title = tr(Text::l_title), p.body = legal_text(), p.width = 1120;
    p.fill = [this](Page &q) {
        Item box(tr(Text::l_check)), yes(tr(disc_ == DiscCheck::ok ? Text::l_accept : Text::l_accept_iso)), no(tr(Text::m_quit));
        box.check = legal_ticked_, box.go = [this] { legal_ticked_ = !legal_ticked_, refresh(); };
        if (!legal_ticked_) yes.why = tr(Text::l_why);
        yes.go = [this] {
            change([this] { settings_.legal = true; });
            enter_menu();
            if (disc_ != DiscCheck::ok) browse_disc();
        };
        no.go = [this] { quit(); };
        q.items = {box, yes, no};
    };
    p.back = [this] { quit(); };
    push(std::move(p));
}

void App::legal_info() {
    Page p;
    p.look = Page::Look::reading, p.title = tr(Text::l_info), p.body = legal_text();
    push(std::move(p));
}

static Text disc_text(DiscCheck c) {
    switch (c) {
    case DiscCheck::missing: return Text::why_no_iso;
    case DiscCheck::unreadable: return Text::d_unreadable;
    case DiscCheck::not_a_game: return Text::d_not_game;
    case DiscCheck::other_region: return Text::d_region;
    case DiscCheck::other_game: return Text::d_other;
    default: return Text::d_damaged;
    }
}
std::string App::disc_reason() const { return disc_ == DiscCheck::ok ? std::string() : tr(disc_text(disc_)); }

void App::use_disc(const std::filesystem::path &iso) {
    const DiscCheck c = check_disc(iso);
    if (c != DiscCheck::ok) return message(tr(Text::d_title), {tr(disc_text(c))});  // el que hubiera sigue valiendo
    disc_ = c, args_.iso.clear();
    change([&] { settings_.iso = util::to_utf8(iso); });  // se usa donde está: no se copia
    if (settings_.menu_music) music_.play(iso, theme_.music, theme_.music_in);
    refresh();
}

void App::browse_disc() {
    if (!args_.script.empty()) return note("con guion no se abre el selector: usa «disco RUTA»");
    std::vector<wchar_t> name(32768);
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o, o.hwndOwner = static_cast<HWND>(window_.handle()), o.lpstrFile = name.data(), o.nMaxFile = static_cast<DWORD>(name.size());
    o.lpstrFilter = L"ISO (*.iso)\0*.iso\0", o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&o)) use_disc(name.data());
}

void App::build() {
    Page p;
    p.look = Page::Look::dialog, p.title = tr(Text::b_title), p.width = 940;
    build_seen_ = builder_.state().change;
    p.fill = [this](Page &q) {
        const auto s = builder_.state();
        q.body.clear(), q.lines.clear(), q.title = tr(Text::b_title);
        const auto item = [&](Text t, std::function<void()> go) { Item i(tr(t)); i.go = std::move(go); q.items.push_back(i); };
        const auto start = [this] { builder_.start(places_, std::filesystem::absolute(disc_file()), args_.data), refresh(); };
        using Failure = Builder::Failure;
        if (s.running) return item(Text::cancel, [this] { pages_.back()->back(); });
        if (s.done) return q.body = {tr(Text::b_done)}, item(Text::h_accept, [this] { pages_.clear(), main_menu(); }), item(Text::i_offer, [this] { pages_.clear(), main_menu(), options_movies(); });
        if (s.failure == Failure::none) return q.body = {tr(Text::b_ask)}, item(Text::b_start, start), item(Text::cancel, [this] { pop(); });
        q.body = {failure_text(s.failure)};
        if (!s.detail.empty()) q.body.push_back(""), q.body.push_back(s.detail);
        item(Text::b_retry, start);
        if (s.failure != Failure::cancelled && s.failure != Failure::kit && s.failure != Failure::space) item(Text::b_log, [this] { read_log(); });
        item(Text::close, [this] { pop(); });
    };
    p.progress = [this](Progress &g) {
        const auto s = builder_.state();
        if (!s.running) {
            if (s.done && !prepared()) if (const auto why = ee::load_module(places_.module()); !why.empty()) note(why);
            return false;
        }
        const int step = static_cast<int>(s.step), t = static_cast<int>(s.seconds);
        char clock[16];
        std::snprintf(clock, sizeof clock, "%d:%02d", t / 60, t % 60);
        g.label = step_text(s.step), g.detail = tr(Text::b_step, std::to_string(step + 1), std::to_string(Builder::kSteps), clock);
        if (s.total) g.part = static_cast<double>(s.made) / s.total, g.detail += " · " + tr(Text::b_files, std::to_string(s.made), std::to_string(s.total));
        return true;
    };
    p.back = [this] {
        if (!builder_.state().running) return pop();
        ask(tr(Text::b_title), {tr(Text::b_cancel_ask)}, tr(Text::yes), [this] { builder_.cancel(); }, tr(Text::no));
    };
    push(std::move(p));
}

void App::read_log() {
    Page p;
    p.look = Page::Look::reading, p.title = tr(Text::b_log);
    std::ifstream f(args_.data / "config" / "recompilacion.log");
    for (std::string line; std::getline(f, line);) {
        p.body.push_back(line.substr(0, 400));
        if (p.body.size() > 120) p.body.erase(p.body.begin());
    }
    p.cursor_y = 1e9f;  // el final, que es donde está el problema
    push(std::move(p));
}

void App::restart() {
    end_game();  // el perfil tiene que quedar libre
    if (launch_process(places_.exe, args_.again, places_.root)) return quit();
    message(tr(Text::problem), {tr(Text::b_f_replace)});
}

// Sale con 0 si la aventura queda lista. Avance: «progress 0.42 texto»; disco que no vale: «wrong-input game motivo». Lo último que se escribe es el motivo.
int prepare(const std::vector<std::string> &given) {
    const auto args = split_options(given);
    Places places = find_places();
    std::filesystem::path iso, data;
    bool accepted = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const bool more = i + 1 < args.size();
        if (args[i] == "--iso" && more) iso = std::filesystem::absolute(util::from_utf8(args[++i]));
        else if (args[i] == "--datos" && more) data = std::filesystem::absolute(util::from_utf8(args[++i]));
        else if (args[i] == "--acepto-aviso-legal") accepted = true;
        else return std::printf("error: %s\n", args[i].c_str()), 2;
    }
    const auto say = [](const std::string &s) { std::printf("%s\n", s.c_str()), std::fflush(stdout); };
    if (data.empty()) data = data_folder(places.root);
    places.adventure = data / "aventura";
    const auto file = data / "config" / "launcher.conf";
    std::vector<std::string> notes;
    Settings settings = Settings::load(file, notes);
    set_language(settings.language ? *settings.language : system_language());
    if (!settings.legal && !accepted) {  // antes de nada que toque el disco, como en la ventana
        for (const auto &l : legal_text()) if (!l.empty()) say(l);
        return say(std::string(tr(Text::l_check)) + ": --acepto-aviso-legal"), 1;
    }
    if (!settings.legal) settings.legal = true, settings.save(file);

    std::error_code ec;
    if (!iso.empty())
        if (const DiscCheck c = check_disc(iso); c != DiscCheck::ok) return say(std::string("wrong-input game ") + tr(disc_text(c))), 1;
    if (std::filesystem::exists(places.adventure / "SLES_539.74.elf", ec) && ee::load_module(places.module()).empty()) return say("progress 1 Already built"), 0;
    if (iso.empty()) return say(tr(Text::why_no_iso)), 1;

    Builder builder;
    builder.start(places, iso, data);
    static constexpr double from[] = {0, 0.03, 0.05, 0.1, 0.92, 0.95, 1};  // casi todo el tiempo es compilar
    for (std::string last;; Sleep(100)) {
        const auto s = builder.state();
        if (!s.running) {
            if (s.done) return say(std::string("progress 1 ") + tr(Text::b_done)), 0;
            if (!s.detail.empty()) say(s.detail);
            if (s.failure == Builder::Failure::disc) return say(std::string("wrong-input game ") + failure_text(s.failure)), 1;
            return say(failure_text(s.failure)), 1;
        }
        const int step = static_cast<int>(s.step);
        char part[16];
        std::snprintf(part, sizeof part, "%.3f", from[step] + (from[step + 1] - from[step]) * (s.total ? static_cast<double>(s.made) / s.total : 0));
        std::string now = std::string("progress ") + part + " " + step_text(s.step);
        if (s.total) now += " · " + tr(Text::b_files, std::to_string(s.made), std::to_string(s.total));
        if (now != last) say(last = now);
    }
}

}
