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
}

bool App::prepared() const { return ee::available() && ee::vu1_available(); }

void App::enter_menu() {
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
    disc_ = c;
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
        static constexpr Text why[] = {Text::b_ask, Text::b_f_cancelled, Text::b_f_kit, Text::b_f_space, Text::d_damaged, Text::b_f_translate, Text::b_f_compile, Text::b_f_replace, Text::b_f_verify};
        q.body = {tr(why[static_cast<int>(s.failure)])};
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
        static constexpr Text names[] = {Text::b_check, Text::b_extract, Text::b_translate, Text::b_compile, Text::b_link, Text::b_verify};
        const int step = static_cast<int>(s.step), t = static_cast<int>(s.seconds);
        char clock[16];
        std::snprintf(clock, sizeof clock, "%d:%02d", t / 60, t % 60);
        g.label = tr(names[step]), g.detail = tr(Text::b_step, std::to_string(step + 1), std::to_string(Builder::kSteps), clock);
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

}
