// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Actualizaciones y créditos.
#include "ee/native_code.hpp"
#include "launcher/app.hpp"
#include "launcher/process.hpp"
#include "launcher/version.hpp"

#include <algorithm>
#include <sstream>

namespace alchemy::launcher {
using Step = Updater::Step;

void App::check_updates() { if (!settings_.releases.empty()) updater_.check(settings_.releases, kVersion); }

void App::updates() {
    if (const auto s = updater_.state().step; !settings_.releases.empty() && (s == Step::idle || s == Step::none || s == Step::failed)) check_updates();
    Page p;
    p.look = Page::Look::dialog, p.width = 1040;
    p.fill = [this](Page &q) {
        const auto s = updater_.state();
        const auto item = [&](Text t, std::function<void()> go, const std::string &why = {}) { Item i(tr(t)); i.go = std::move(go), i.why = why; q.items.push_back(i); };
        const auto close = [&] { item(Text::close, [this] { pop(); }); };
        const auto previous = [&] {
            if (can_restore(updates_dir())) item(Text::u_restore, [this] { ask(tr(Text::u_restore), {tr(Text::u_restore_ask)}, tr(Text::yes), [this] { swap_program(true); }, tr(Text::no)); }, in_game() ? tr(Text::u_in_game) : "");
        };
        q.title = tr(Text::m_updates), q.body.clear(), q.lines.clear();
        if (managed()) return q.body = {tr(Text::u_managed), "", tr(Text::version, kVersion)}, close();
        if (settings_.releases.empty()) return q.body = {tr(Text::u_none_yet), "", tr(Text::version, kVersion)}, previous(), close();
        std::error_code ec;
        const std::string here = !std::filesystem::exists(places_.root / "kit" / "kit.txt", ec) ? tr(Text::u_not_installed) : in_game() ? tr(Text::u_in_game) : "";
        switch (s.step) {
        case Step::idle: case Step::checking: case Step::checking_package: return close();
        case Step::downloading: return item(Text::cancel, [this] { updater_.cancel(); });
        case Step::none: return q.body = {tr(Text::u_latest), "", tr(Text::version, kVersion)}, previous(), close();
        case Step::found: {
            const auto &r = s.release;
            q.title = tr(Text::u_found, r.version);
            std::istringstream notes(r.notes);
            int n = 0;
            for (std::string l; std::getline(notes, l) && n < 14; ++n) q.body.push_back(l.substr(0, 300));
            q.body.push_back(""), q.body.push_back(tr(r.module == ee::module_id() ? Text::u_no_rebuild : Text::u_rebuild));
            const bool same = !r.runtime.empty() && identity_ && identity_->runtime.starts_with(r.runtime);
            q.body.push_back(tr(same ? Text::u_states_fine : Text::u_states)), q.body.push_back(tr(Text::u_kept));
            item(Text::u_download, [this] { updater_.download(updates_dir()); }, here);
            return close();
        }
        case Step::ready: return q.body = {tr(Text::u_ready)}, item(Text::u_apply, [this] { swap_program(false); }, here), close();
        case Step::failed: {
            static constexpr Text why[] = {Text::u_f_network, Text::u_f_network, Text::u_f_answer, Text::u_f_hash, Text::u_f_package, Text::u_f_space, Text::b_f_cancelled};
            q.body = {tr(why[static_cast<int>(s.failure)])};
            if (!s.detail.empty()) q.body.push_back(s.detail);
            return item(Text::retry, [this] { check_updates(); }), previous(), close();
        }
        }
    };
    p.progress = [this](Progress &g) {
        const auto s = updater_.state();
        if (settings_.releases.empty() || (s.step != Step::checking && s.step != Step::downloading && s.step != Step::checking_package)) return false;
        g.label = tr(s.step == Step::downloading ? Text::u_downloading : s.step == Step::checking ? Text::boot_updates : Text::u_checking);
        if (s.step == Step::downloading && s.release.bytes) {
            char t[48];
            std::snprintf(t, sizeof t, "%.0f / %.0f MB", static_cast<double>(s.got) / 1e6, static_cast<double>(s.release.bytes) / 1e6);
            g.part = static_cast<double>(s.got) / static_cast<double>(s.release.bytes), g.detail = t;
        }
        return true;
    };
    push(std::move(p));
}

// El programa en marcha se puede cambiar de nombre, así que la sustitución se hace desde aquí mismo y al terminar se abre el nuevo.
void App::swap_program(bool back) {
    zing_.stop(), end_game();
    try {
        if (back) restore_previous(places_.root, updates_dir());
        else apply_update(places_.root, updater_.package(), updates_dir(), updater_.state().release.version);
    } catch (const std::exception &e) {
        note(e.what());
        return message(tr(Text::problem), {tr(Text::u_f_apply), e.what()});
    }
    restart();
}

void App::credits() {
    Page p;
    p.look = Page::Look::dialog, p.width = 1120;
    p.fill = [this](Page &q) {
        q.title = tr(Text::m_credits), q.lines.clear();
        q.body = {"DQ8 Native Recomp " + std::string(kVersion), tr(Text::k_project), "", tr(Text::k_game), "© ARMOR PROJECT / BIRD STUDIO / LEVEL-5 / SQUARE ENIX", "", tr(Text::k_tools),
                  "ps2rt · PS2 Web Recomp, Samir Nuri (MIT) · IronGS Core · CoreGS, GT4Recomp (Apache 2.0) · Play! (BSD) · AMD FSR 1 (MIT) · stb_image · xxHash (BSD) · Charis SIL (SIL OFL 1.1) · LLVM (Apache 2.0) · ONNX Runtime (MIT) · DirectML (Microsoft) · DirectX Shader Compiler (Microsoft) · AnimeSR (Apache 2.0) · RIFE (MIT)", tr(Text::k_licenses)};
        Item legal(tr(Text::l_info)), close(tr(Text::close));
        legal.go = [this] { legal_info(); }, close.go = [this] { pop(); };
        q.items = {legal, close}, q.cursor = std::max(q.cursor, 0);
    };
    push(std::move(p));
}

}
