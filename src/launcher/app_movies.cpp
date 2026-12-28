// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Cinemáticas restauradas con ZING (docs/ZING.md). Lo que no esté hecho se ve como en el disco.
#include "launcher/app.hpp"

#include <algorithm>

#define NOMINMAX
#include <windows.h>
#include <commdlg.h>

namespace alchemy::launcher {
using Kind = ZingJob::Kind;

std::filesystem::path App::zing_exe() const { return places_.exe.parent_path() / "alchemy_zing.exe"; }

void App::zing(Kind kind, std::vector<std::string> args) {
    const auto path = [](const std::filesystem::path &f) { return util::to_utf8(f); };
    args.insert(args.end(), {"--iso", path(std::filesystem::absolute(disc_file())), "--dir", path(args_.data / "cinematicas")});
    if (kind != Kind::pack_in) args.insert(args.end(), {"--calidad", std::to_string(settings_.movies ? settings_.movies : 1080), "--fps", std::to_string(settings_.movies_fps)});
    if (kind == Kind::status || kind == Kind::make) args.insert(args.end(), {"--aspecto", settings_.wide ? "16:9" : "4:3"});
    zing_.start(kind, std::move(args), zing_exe(), args_.data);
}

static std::string gigas(double v) {
    char t[24];
    std::snprintf(t, sizeof t, "%.1f GB", v);
    return t;
}

void App::options_movies() {
    if (std::error_code ec; settings_.movies && !zing_.state().running && disc_ == DiscCheck::ok && std::filesystem::exists(zing_exe(), ec)) zing(Kind::status, {"estado"});
    Page p;
    p.fill = [this](Page &q) {
        q.title = tr(Text::o_movies);
        const auto s = zing_.state();
        const bool busy = s.running && s.kind != Kind::status;
        const auto pick = [&](Text t, Text help, std::vector<std::string> names, int at, std::function<void(int)> set, const char *why = "") {
            Item i(tr(t), tr(help));
            const int n = static_cast<int>(names.size());
            i.value = names[static_cast<std::size_t>(at)], i.why = busy ? tr(Text::i_busy) : why;
            i.change = [=, this](int by) {
                change([&] { set((at + by + n) % n); });
                if (settings_.movies) zing(Kind::status, {"estado"});
            };
            q.items.push_back(i);
        };
        static constexpr int heights[] = {0, 720, 1080, 2160};
        const char *none = settings_.movies ? "" : tr(Text::i_original_why);
        pick(Text::i_quality, Text::i_quality_help, {tr(Text::i_original), "HD 720p", "Full HD 1080p", "4K"}, static_cast<int>(std::find(heights, heights + 4, settings_.movies) - heights), [this](int v) { settings_.movies = heights[v]; });
        pick(Text::i_fps, Text::i_fps_help, {tr(Text::i_fps_original), "60 FPS"}, settings_.movies_fps == 60, [this](int v) { settings_.movies_fps = v ? 60 : 25; }, none);
        pick(Text::i_background, Text::i_background_help, {tr(Text::off), tr(Text::i_eco), tr(Text::i_balanced), "Turbo"}, settings_.background, [this](int v) { settings_.background = v; }, none);
        pick(Text::i_battery, Text::i_battery_help, {tr(Text::off), tr(Text::on)}, settings_.on_battery, [this](int v) { settings_.on_battery = v; }, settings_.movies && settings_.background ? "" : settings_.movies ? tr(Text::i_battery_why) : none);
        std::error_code ec;
        std::string why = disc_reason();
        if (!std::filesystem::exists(zing_exe(), ec)) why = tr(Text::i_no_tool);
        Item state(tr(Text::i_state)), make(tr(Text::i_prepare), tr(Text::i_prepare_help)), out(tr(Text::i_export), tr(Text::i_export_help)), in(tr(Text::i_import), tr(Text::i_import_help));
        if (!settings_.movies) state.value = tr(Text::i_original);
        else if (busy) state.value = tr(Text::i_working);
        else if (s.running) state.value = "…";
        else if (s.total) state.value = s.missing ? tr(Text::i_ready, std::to_string((s.total - s.missing) * 100 / s.total)) : tr(Text::i_all_ready), state.help = tr(Text::i_space, gigas(s.used_gb), gigas(s.more_gb));
        make.why = why.empty() ? none : why.c_str(), out.why = why.empty() ? none : why.c_str(), in.why = why;
        make.go = [this] { zing_.state().running && zing_.state().kind != Kind::status ? zing_page() : prepare_movies(); };
        if (busy) out.why = in.why = tr(Text::i_busy);
        out.go = [this] { pack(true); }, in.go = [this] { pack(false); };
        q.items.insert(q.items.end(), {state, make, out, in});
    };
    push(std::move(p));
}

void App::prepare_movies() {
    Page p;
    p.look = Page::Look::dialog, p.title = tr(Text::i_prepare), p.width = 980;
    const auto s = zing_.state();
    p.body = {tr(Text::i_ask)};
    if (s.missing) p.body.push_back(tr(Text::i_space, gigas(s.used_gb), gigas(s.more_gb)));
    static constexpr const char *profiles[] = {"auto", "eco", "equilibrado", "turbo"};
    const auto go = [this](std::vector<std::string> args) {
        args.insert(args.begin(), "generar"), args.insert(args.end(), {"--perfil", profiles[settings_.background]});
        return [this, args] { pop(), zing(Kind::make, args), zing_page(); };
    };
    Item first(tr(Text::i_first)), all(tr(Text::i_all)), no(tr(Text::cancel));
    first.go = go({"--primeras", "auto"}), all.go = go({}), no.go = [this] { pop(); };
    p.items = {first, all, no};
    push(std::move(p));
}

void App::zing_page() {
    Page p;
    p.look = Page::Look::dialog, p.width = 940;
    p.fill = [this](Page &q) {
        const auto s = zing_.state();
        q.body.clear(), q.lines.clear();
        q.title = tr(s.kind == Kind::pack_out ? Text::i_export : s.kind == Kind::pack_in ? Text::i_import : Text::i_prepare);
        const auto item = [&](Text t, std::function<void()> go) { Item i(tr(t)); i.go = std::move(go); q.items.push_back(i); };
        if (s.running) {
            if (s.kind == Kind::make) item(Text::i_hide, [this] { pop(); });
            return item(Text::cancel, [this] { zing_.cancel(); });
        }
        q.body = {tr(s.cancelled ? Text::i_cancelled : s.ok ? Text::i_done : Text::i_failed)};
        if (!s.error.empty()) q.body.push_back(s.error);
        item(Text::close, [this] { pop(), zing(Kind::status, {"estado"}); });
    };
    p.progress = [this](Progress &g) {
        const auto s = zing_.state();
        if (!s.running) return false;
        const bool waits = !s.state.empty() && s.state != "generando";
        g.part = s.part, g.label = tr(waits ? Text::i_waiting : Text::i_working), g.detail = s.left.empty() ? "" : tr(Text::i_left, s.left);
        return true;
    };
    p.back = [this] {
        if (const auto s = zing_.state(); s.running && s.kind != Kind::make) return;
        pop();
    };
    push(std::move(p));
}

void App::pack(bool out) {
    std::vector<wchar_t> name(32768);
    std::string file = script_file_;
    if (args_.script.empty()) {
        OPENFILENAMEW o{};
        o.lStructSize = sizeof o, o.hwndOwner = static_cast<HWND>(window_.handle()), o.lpstrFile = name.data(), o.nMaxFile = static_cast<DWORD>(name.size());
        o.lpstrFilter = L"ZING Portable Pack (*.zing)\0*.zing\0", o.lpstrDefExt = L"zing", o.Flags = OFN_HIDEREADONLY | OFN_NOCHANGEDIR | (out ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
        if (!(out ? GetSaveFileNameW(&o) : GetOpenFileNameW(&o))) return;
        file = util::to_utf8(name.data());
    }
    if (file.empty()) return note("con guion no se abre el selector: usa «fichero RUTA»");
    zing(out ? Kind::pack_out : Kind::pack_in, {out ? "exportar" : "importar", file});
    zing_page();
}

}
