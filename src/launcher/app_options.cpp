// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launcher/app.hpp"
#include "launcher/version.hpp"
#include "simd/cpu_features.hpp"

#include <algorithm>

#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <wrl/client.h>

namespace alchemy::launcher {
namespace {
std::string on_off(bool b) { return tr(b ? Text::on : Text::off); }
int index(const std::vector<int> &v, int x) { return static_cast<int>(std::find(v.begin(), v.end(), x) - v.begin()); }
Item disabled(const char *label, const std::string &value, const char *why) {
    Item i(label);
    i.value = value, i.why = why;
    return i;
}
}

void App::change(const std::function<void()> &f) {
    const Settings before = settings_;
    f();
    if (settings_ == before) return;
    try { settings_.save(config_file()); } catch (const std::exception &e) { note(e.what()); }
    refresh();
}

void App::apply_language() { set_language(args_.language ? *args_.language : settings_.language.value_or(system_language())); }

void App::apply_display() {
    using Mode = gfx::Window::Mode;
    static const std::pair<int, int> sizes[] = {{720, 1280}, {900, 1600}, {1080, 1920}, {1440, 2560}, {2160, 3840}};
    std::uint32_t w = 0, h = 0;
    for (const auto &[lines, columns] : sizes) if (lines == settings_.output) w = static_cast<std::uint32_t>(columns), h = static_cast<std::uint32_t>(lines);
    if (settings_.display == Display::window) {
        if (!h) w = 1280, h = 720;
        window_.set_mode(Mode::windowed, w, h);
    } else if (!window_.set_mode(settings_.display == Display::fullscreen ? Mode::fullscreen : Mode::borderless, w, h)) note("el monitor no admite esa resolucion: se usa la del escritorio");
}

void App::options() {
    Page p;
    p.title = tr(Text::m_options), p.width = 760;
    p.fill = [this](Page &q) {
        q.title = tr(Text::m_options);
        const auto add = [&](Text t, void (App::*open)()) { Item i(tr(t)); i.go = [this, open] { (this->*open)(); }; q.items.push_back(i); };
        add(Text::o_general, &App::options_general), add(Text::o_graphics, &App::options_graphics), add(Text::o_sound, &App::options_sound), add(Text::o_movies, &App::options_movies);
        add(Text::o_controls, &App::options_controls), add(Text::o_system, &App::options_system);
    };
    push(std::move(p));
}

// Una opción con varios valores: izquierda y derecha los recorren.
static Item choice(Text label, Text help, const std::vector<std::string> &names, int at, std::function<void(int)> set) {
    Item i(tr(label), tr(help));
    const int n = static_cast<int>(names.size());
    at = std::clamp(at, 0, n - 1), i.value = names[static_cast<std::size_t>(at)];
    i.change = [=](int by) { set((at + by + n) % n); };
    return i;
}

void App::options_general() {
    Page p;
    p.fill = [this](Page &q) {
        q.title = tr(Text::o_general);
        std::vector<std::string> names{tr(Text::g_language_auto, language_name(system_language()))};
        for (int i = 0; i < kLanguages; ++i) names.push_back(language_name(static_cast<Language>(i)));
        q.items.push_back(choice(Text::g_language, Text::g_language_help, names, settings_.language ? static_cast<int>(*settings_.language) + 1 : 0, [this](int v) {
            change([&] { settings_.language = v ? std::optional(static_cast<Language>(v - 1)) : std::nullopt, args_.language.reset(), apply_language(); });
        }));
        q.items.push_back(choice(Text::g_mode, Text::g_mode_help, {tr(Text::g_mode_original), tr(Text::g_mode_enhanced)}, settings_.enhanced, [this](int v) { change([&] { settings_.enhanced = v; }); }));
        static const std::vector<int> fps{30, 40, 50, 60};
        Item f = choice(Text::g_fps, Text::g_fps_help, {"30", "40", "50", "60"}, index(fps, settings_.fps), [this](int v) { change([&] { settings_.fps = fps[static_cast<std::size_t>(v)]; }); });
        if (!settings_.enhanced) f.why = tr(Text::g_fps_why);
        q.items.push_back(f);
        q.items.push_back(choice(Text::g_hd_text, Text::g_hd_text_help, {on_off(false), on_off(true)}, settings_.hd_text, [this](int v) { change([&] { settings_.hd_text = v; }); }));
    };
    push(std::move(p));
}

void App::options_graphics() {
    Page p;
    p.fill = [this](Page &q) {
        q.title = tr(Text::o_graphics);
        q.items.push_back(choice(Text::v_window, Text::v_window_help, {tr(Text::v_fullscreen), tr(Text::v_borderless), tr(Text::v_windowed)}, static_cast<int>(settings_.display), [this](int v) { change([&] { settings_.display = static_cast<Display>(v), apply_display(); }); }));
        DEVMODEW d{};
        d.dmSize = sizeof d;
        EnumDisplaySettingsW(nullptr, ENUM_REGISTRY_SETTINGS, &d);
        std::vector<int> heights{0};
        std::vector<std::string> names{tr(Text::v_native, std::to_string(d.dmPelsWidth) + " × " + std::to_string(d.dmPelsHeight))};
        for (const auto &[h, w] : {std::pair{720, 1280}, {900, 1600}, {1080, 1920}, {1440, 2560}, {2160, 3840}})
            if (h <= static_cast<int>(d.dmPelsHeight) && w <= static_cast<int>(d.dmPelsWidth)) heights.push_back(h), names.push_back(std::to_string(w) + " × " + std::to_string(h));  // solo lo que cabe en este monitor
        Item r = choice(Text::v_output, Text::v_output_help, names, index(heights, settings_.output) % static_cast<int>(heights.size()), [this, heights](int v) { change([&] { settings_.output = heights[static_cast<std::size_t>(v)], apply_display(); }); });
        if (settings_.display == Display::borderless) r.why = tr(Text::v_output_why), r.value = names[0];
        q.items.push_back(r);
        q.items.push_back(choice(Text::v_aspect, Text::v_aspect_help, {"4:3", "16:9"}, settings_.wide, [this](int v) { change([&] { settings_.wide = v; }); }));
        static constexpr launch::GpuApi apis[] = {launch::GpuApi::automatic, launch::GpuApi::d3d11, launch::GpuApi::d3d12, launch::GpuApi::vulkan};
        q.items.push_back(choice(Text::v_api, Text::v_api_help, {tr(Text::automatic), "DirectX 11", "DirectX 12", "Vulkan"}, static_cast<int>(std::find(apis, apis + 4, settings_.api) - apis), [this](int v) { change([&] { settings_.api = apis[v]; }); }));
        q.items.push_back(choice(Text::v_scale, Text::v_scale_help, {"x1", "x2"}, settings_.scale - 1, [this](int v) { change([&] { settings_.scale = v + 1; }); }));
        q.items.push_back(choice(Text::v_filter, Text::v_filter_help, {tr(Text::v_bilinear), "Lanczos", "FSR 1"}, static_cast<int>(settings_.filter), [this](int v) { change([&] { settings_.filter = static_cast<launch::Filter>(v); }); }));
        q.items.push_back(choice(Text::v_vsync, Text::v_vsync_help, {on_off(false), on_off(true)}, settings_.vsync, [this](int v) { change([&] { settings_.vsync = v; }); }));
    };
    push(std::move(p));
}

void App::options_sound() {
    Page p;
    p.fill = [this](Page &q) {
        q.title = tr(Text::o_sound);
        Item v(tr(Text::s_volume), tr(Text::s_volume_help));
        v.value = std::to_string(settings_.volume) + " %";
        v.change = [this](int by) { change([&] { settings_.volume = std::clamp(settings_.volume + by * 5, 0, 100), music_.volume(static_cast<float>(theme_.music_volume * settings_.volume / 100)); }); };
        q.items.push_back(v);
        q.items.push_back(choice(Text::s_menu_music, Text::s_menu_music_help, {on_off(false), on_off(true)}, settings_.menu_music, [this](int on) {
            change([&] { settings_.menu_music = on; });
            if (!on) music_.fade_out(0.4);
            else if (disc_ == DiscCheck::ok) music_.play(disc_file(), theme_.music, theme_.music_in);
        }));
        q.items.push_back(disabled(tr(Text::s_device), tr(Text::s_device_system), tr(Text::s_device_why)));
        q.items.push_back(disabled(tr(Text::s_mix), tr(Text::s_mix_value), tr(Text::s_mix_why)));
    };
    push(std::move(p));
}

void App::options_controls() {
    Page p;
    p.fill = [this](Page &q) {
        q.title = tr(Text::o_controls);
        static constexpr const char *brands[] = {"", "Xbox / XInput", "PlayStation", "Nintendo"};
        Item pad(tr(Text::c_pad));
        pad.value = brand_ == gfx::PadBrand::none ? tr(Text::c_pad_none) : brands[static_cast<int>(brand_)];
        if (brand_ == gfx::PadBrand::playstation || brand_ == gfx::PadBrand::nintendo) pad.help = tr(Text::c_pad_limits);
        else pad.help = tr(Text::c_keys);
        q.items.push_back(pad);
        q.items.push_back(choice(Text::c_icons, Text::c_icons_help, {tr(Text::automatic), "Xbox", "PlayStation", "Nintendo", tr(Text::c_keyboard)}, static_cast<int>(settings_.icons), [this](int v) { change([&] { settings_.icons = static_cast<IconChoice>(v); }); }));
        const auto camera = [&](Text label, Text help, bool Settings::*axis) {
            q.items.push_back(choice(label, help, {tr(Text::no), tr(Text::yes)}, settings_.*axis, [this, axis](int v) {
                change([&] { settings_.*axis = v, settings_.camera_chosen = true; });
                if (control_) control_->camera = this->camera();
            }));
        };
        camera(Text::c_camera_x, Text::c_camera_x_help, &Settings::camera_x), camera(Text::c_camera_y, Text::c_camera_y_help, &Settings::camera_y);
        q.items.push_back(choice(Text::c_vibration, Text::c_vibration_help, {on_off(false), on_off(true)}, settings_.vibration, [this](int v) { change([&] { settings_.vibration = v; }); }));
        q.items.push_back(choice(Text::c_start, Text::c_start_help, {tr(Text::c_start_pause), tr(Text::c_start_classic)}, settings_.classic_start, [this](int v) { change([&] { settings_.classic_start = v; }); }));
    };
    push(std::move(p));
}

void App::options_system() {
    Page p;
    p.fill = [this](Page &q) {
        q.title = tr(Text::o_system);
        q.items.push_back(choice(Text::y_fps, Text::y_fps, {on_off(false), on_off(true)}, settings_.show_fps, [this](int v) { change([&] { settings_.show_fps = v; }); }));
        q.items.back().help.clear();
        Item info(tr(Text::y_info)), version(tr(Text::y_version)), link(tr(Text::y_shortcut), tr(Text::y_shortcut_help)), reset(tr(Text::y_reset));
        info.go = [this] { diagnostics(); };
        version.value = kVersion;
        link.go = [this] { shortcuts(); };
        reset.go = [this] {
            ask(tr(Text::y_reset), {tr(Text::y_reset_ask)}, tr(Text::yes), [this] {
                change([&] { Settings s; s.iso = settings_.iso, s.releases = settings_.releases, s.welcomed = settings_.welcomed, s.legal = settings_.legal, s.camera_chosen = true, settings_ = s, apply_language(), apply_display(); });
                if (control_) control_->camera = camera();
            }, tr(Text::no));
        };
        Item news(tr(Text::y_updates));
        news.go = [this] { updates(); };
        q.items.insert(q.items.end(), {info, version, news});
        if (!managed()) q.items.push_back(link);  // el acceso directo lo hace quien instala, y abriría el juego sin sus datos
        q.items.push_back(reset);
    };
    push(std::move(p));
}

void App::diagnostics() {
    Page p;
    p.look = Page::Look::reading, p.title = tr(Text::y_info);
    const auto cpu = simd::detect();
    const auto path = [](const std::filesystem::path &f) { return util::to_utf8(f); };
    p.body = {"DQ8 Native Recomp " + std::string(kVersion), "CPU: " + cpu.brand + (cpu.usable(simd::Isa::Avx2) ? " · AVX2" : cpu.usable(simd::Isa::Sse41) ? " · SSE4.1" : " · SSE2") + ", " + std::to_string(cpu.logical_cpus), "GPU: " + canvas_.device(), "ISO: " + path(disc_file()), "Tema: " + theme_.name, "Datos: " + path(args_.data)};
    for (const auto &n : notes_) p.body.push_back(n);
    push(std::move(p));
}

void App::shortcuts() {
    using Microsoft::WRL::ComPtr;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::wstring exe(32768, L'\0');
    exe.resize(GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size())));
    bool ok = true;
    for (const GUID &where : {FOLDERID_Desktop, FOLDERID_Programs}) {
        PWSTR folder = nullptr;
        ComPtr<IShellLinkW> link;
        ComPtr<IPersistFile> file;
        ok = ok && SUCCEEDED(SHGetKnownFolderPath(where, 0, nullptr, &folder)) && SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) && SUCCEEDED(link->SetPath(exe.c_str())) &&
             SUCCEEDED(link->SetWorkingDirectory(args_.root.c_str())) && SUCCEEDED(link->SetIconLocation(exe.c_str(), 0)) && SUCCEEDED(link.As(&file)) && SUCCEEDED(file->Save((std::filesystem::path(folder) / L"DQ8 Native Recomp.lnk").c_str(), TRUE));
        CoTaskMemFree(folder);
    }
    message(ok ? tr(Text::y_shortcut) : tr(Text::problem), {ok ? tr(Text::y_shortcut_done) : tr(Text::unknown)});
}

}
