// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launcher/app.hpp"
#include "ee/native_code.hpp"
#include "launcher/process.hpp"
#include "launcher/version.hpp"
#include "util/sleep.hpp"

#include <algorithm>
#include <cmath>
#include <charconv>
#include <fstream>

#define NOMINMAX
#include <windows.h>

namespace alchemy::launcher {
namespace {
std::string letter(char32_t c) {
    std::string s;
    if (c < 0x80) s += static_cast<char>(c);
    else if (c < 0x800) s += static_cast<char>(0xC0 | c >> 6), s += static_cast<char>(0x80 | (c & 63));
    else s += static_cast<char>(0xE0 | c >> 12), s += static_cast<char>(0x80 | (c >> 6 & 63)), s += static_cast<char>(0x80 | (c & 63));
    return s;
}
int letters(const std::string &s) { return static_cast<int>(std::count_if(s.begin(), s.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; })); }
}

std::vector<std::string> split_options(const std::vector<std::string> &args) {
    std::vector<std::string> out;
    for (const auto &s : args) {
        const auto eq = s.starts_with("--") ? s.find('=') : std::string::npos;
        out.push_back(s.substr(0, eq));
        if (eq != std::string::npos) out.push_back(s.substr(eq + 1));
    }
    return out;
}

int run(const std::vector<std::string> &given) {
    const auto args = split_options(given);
    Arguments a;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const auto next = [&]() -> std::string { return i + 1 < args.size() ? args[++i] : std::string(); };
        if (args[i] == "--guion") a.script = std::filesystem::absolute(util::from_utf8(next()));
        else if (args[i] == "--datos") a.data = std::filesystem::absolute(util::from_utf8(next()));
        else if (args[i] == "--iso") a.iso = std::filesystem::absolute(util::from_utf8(next()));
        else if (args[i] == "--jugar") a.play = true;
        else if (args[i] == "--perfil") a.profile = next();
        else if (args[i] == "--tema") a.theme = next();
        else if (args[i] == "--idioma") a.language = language_from(next());
        else if (args[i] == "--ventana") {
            if (const auto s = next(); std::sscanf(s.c_str(), "%ux%u", &a.width, &a.height) != 2 || a.width < 320 || a.height < 240 || a.width > 7680 || a.height > 4320) return std::fprintf(stderr, "error: --ventana ANCHOxALTO\n"), 2;
        } else if (args[i] == "--raiz") a.root = std::filesystem::absolute(util::from_utf8(next()));
        else return std::fprintf(stderr, "error: no se conoce %s\n", args[i].c_str()), 2;
    }
    a.again = args;
    if (const auto s = std::find(a.again.begin(), a.again.end(), "--guion"); s != a.again.end()) a.again.erase(s, s + 2);
    if (!a.again.empty()) a.again.insert(a.again.begin(), "lanzador");
    if (a.root.empty()) a.root = find_places().root;
    if (a.data.empty()) a.data = data_folder(a.root);
    std::error_code ec;
    if (!managed()) try {
        const auto s = settle_update(a.root, a.data / "actualizaciones");
        if (s.restored) return launch_process(a.root / "DQ8 Native Recomp.exe", a.again, a.root) ? 0 : 1;
        a.updated = s.fresh;
    } catch (const std::exception &e) { std::fprintf(stderr, "[lanzador] actualizacion: %s\n", e.what()); }
    std::filesystem::current_path(a.root, ec);
    return App(std::move(a)).run();
}

App::App(Arguments a) : args_(std::move(a)), settings_(Settings::load(config_file(), notes_)), theme_(load_theme(args_.root, args_.theme.empty() ? settings_.theme : args_.theme, notes_)), ui_(canvas_, theme_), places_(find_places()), saves_(profile_dir()) {
    places_.root = args_.root, places_.adventure = args_.data / "aventura";
    if (managed()) settings_.releases.clear();  // las versiones las pone quien instala: aquí ni se consultan
    if (const auto why = ee::load_module(places_.module()); !why.empty()) note(why);
    apply_language();
    for (const auto &n : notes_) std::fprintf(stderr, "[lanzador] %s\n", n.c_str());
    if (!args_.script.empty()) {
        std::ifstream f(args_.script);
        for (std::string line; std::getline(f, line);) if (!line.empty() && line[0] != '#') script_.push_back(line.back() == '\r' ? line.substr(0, line.size() - 1) : line);
    }
}
App::~App() { end_game(); }

double App::now() const { return static_cast<double>(util::now_ns()) / 1e9; }

std::filesystem::path App::disc_file() const { return !args_.iso.empty() ? args_.iso : settings_.iso.empty() ? find_disc(args_.root / "ISO") : util::from_utf8(settings_.iso); }

bool App::open(std::string &error) {
    const std::uint32_t w = args_.width ? args_.width : 1280, h = args_.height ? args_.height : 720;
    if (!window_.open("DQ8 Native Recomp", w, h, false, error)) return false;
    if (!args_.width) apply_display();
    else window_.set_mode(gfx::Window::Mode::windowed, w, h);
    if (!canvas_.open(window_.handle(), theme_.font, error)) return false;
    logo_ = theme_.logo.empty() ? Picture{} : canvas_.load(theme_.logo);
    if (theme_.background.empty() || !canvas_.backdrop(theme_.background, theme_.zoom, theme_.center)) {
        std::vector<std::uint32_t> map;
        int mw = 0, mh = 0;
        own_map(map, mw, mh), canvas_.backdrop_made(map.data(), mw, mh, theme_.zoom);
    }
    window_.listen(true);
    canvas_.show(true);
    return true;
}

int App::run() {
    if (std::string error; !open(error)) {
        std::fprintf(stderr, "error: %s\n", error.c_str());
        if (args_.script.empty()) MessageBoxW(nullptr, util::from_utf8(error).c_str(), L"DQ8 Native Recomp", MB_ICONERROR);
        return 1;
    }
    boot_at_ = last_ = now();
    music_.volume(static_cast<float>(theme_.music_volume * settings_.volume / 100));
    if (!settings_.releases.empty()) boot_text_ = Text::boot_updates, check_updates();
    disc_check_ = std::async(std::launch::async, [iso = disc_file()] { return check_disc(iso); });
    while (running_) frame();
    end_game();
    music_.fade_out(0.3), music_.cut();
    return exit_;
}

// Como mucho, 60 imágenes por segundo; minimizada, ninguna.
void App::frame() {
    const std::uint64_t t = util::now_ns();
    const bool hidden = window_.minimized();
    if (stage_ == Stage::playing) {  // mientras se juega, la interfaz solo escucha
        window_.poll(4);
        play_input(), tick_game();
        if (!script_.empty()) step_script();
        return;
    }
    if (hidden) window_.poll(100);
    else if (t + 1'000'000 < next_frame_) return window_.poll(static_cast<unsigned>((next_frame_ - t) / 1'000'000));
    else window_.poll(0);
    next_frame_ = std::max(next_frame_ + 16'600'000, t);
    if (window_.close_requested()) {
        window_.forget_close();
        if (in_game()) leave(false);
        else quit();
    }
    input();
    if (!script_.empty()) step_script();
    const double at = now();
    turns_ += std::min(at - last_, 0.25) / theme_.cycle, last_ = at;
    if (stage_ == Stage::boot) boot();
    tick_game();
    if (const unsigned c = builder_.state().change; c != build_seen_) build_seen_ = c, refresh();
    if (const unsigned c = zing_.state().change; c != zing_seen_) zing_seen_ = c, refresh();
    if (const auto u = updater_.state(); u.change != updates_seen_) {
        updates_seen_ = u.change, refresh();
        if (u.step == Updater::Step::found && pages_.size() < 2) notice_ = tr(Text::u_found, u.release.version), notice_at_ = at;
    }
    if (!hidden) draw(at);
    closed_.clear();
}

void App::boot() {
    const double age = now() - boot_at_;
    if (boot_text_ == Text::boot_updates && (updater_.state().step != Updater::Step::checking || age > 1.2)) boot_text_ = Text::boot_install;  // la consulta sigue por su cuenta: nunca retrasa el arranque
    if (disc_check_.valid() && disc_check_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) disc_ = disc_check_.get(), boot_text_ = Text::boot_adventure;
    if (disc_check_.valid() || age < theme_.boot_fade + 0.5) return;
    stage_ = Stage::menu, menu_at_ = now();
    if (!args_.updated.empty()) confirm_update(updates_dir()), notice_ = tr(Text::u_updated, args_.updated), notice_at_ = now();
    if (settings_.legal) enter_menu();
    else legal();
}

void App::draw(double at) {
    const int w = static_cast<int>(window_.width()), h = static_cast<int>(window_.height());
    if (stage_ == Stage::playing) return;
    const bool over = stage_ == Stage::paused;  // la última imagen del juego, oscurecida
    if (!canvas_.begin(w, h, over ? Color{0, 0, 0, 0} : Color{0, 0, 0, 1})) return;
    ui_.size(w, h);
    const double fade = theme_.boot_fade > 0 ? theme_.boot_fade : 0.01;
    const float fw = static_cast<float>(w), fh = static_cast<float>(h);
    canvas_.opacity(static_cast<float>(std::clamp((at - boot_at_) / fade, 0.0, 1.0)));
    if (over) canvas_.fill(0, 0, fw, fh, {0.01f, 0.015f, 0.05f, 0.62f});
    else {
        canvas_.draw_backdrop(turns_);
        // Velo suave en todo el fondo, y algo más donde van las opciones.
        canvas_.fill(0, 0, fw, fh, theme_.veil), canvas_.gradient(0, fh * 0.55f, fw, fh * 0.45f, theme_.veil_menu.with(0), theme_.veil_menu);
    }
    const auto status = [&](const std::string &s, double from) { ui_.text(ui_.columns() / 2, ui_.rows() * 0.86f, 28, theme_.text.with(static_cast<float>(std::clamp((at - from) / 0.4, 0.0, 1.0))), s, Align::center); };
    if (stage_ == Stage::boot) ui_.picture_logo(logo_, std::clamp((at - boot_at_ - 0.2) / fade, 0.0, 1.0), 0.45f), status(tr(boot_text_), boot_at_ + 0.5);
    else if (stage_ == Stage::loading) {
        ui_.picture_logo(logo_, 1, 0.45f);
        if (Progress g; preparing(g)) {
            const float wide = std::min(1100.0f, ui_.columns() - 160);
            float x = ui_.columns() - 44;
            ui_.panel((ui_.columns() - wide) / 2 - 50, ui_.rows() * 0.82f - 52, wide + 100, 156), ui_.bar(g, (ui_.columns() - wide) / 2, ui_.rows() * 0.82f, wide, at);
            ui_.hint(x, ui_.rows() - 34, icons(), Nav::back, tr(Text::s_shaders_skip));
        } else status(tr(Text::boot_adventure), cover_at_);
    }
    else {
        // Se ve la última página, y debajo de un diálogo, la que lo abrió.
        std::size_t first = pages_.size();
        while (first > 0) if (pages_[--first]->look != Page::Look::dialog) break;
        if (first < pages_.size() && pages_[first]->look == Page::Look::menu) {
            const double t = std::clamp((at - menu_at_) / 0.6, 0.0, 1.0), e = t * t * (3 - 2 * t);
            const float from = 0.45f, to = theme_.logo_top + theme_.logo_height / 2;
            if (e < 1 && !over) ui_.picture_logo(logo_, 1, from + (to - from) * static_cast<float>(e));
            else ui_.picture_logo(logo_, 1);
        }
        for (std::size_t i = first; i < pages_.size(); ++i) ui_.draw(*pages_[i], at, icons(), i + 1 == pages_.size());
        ui_.footer(tr(Text::version, kVersion));
        if (at - notice_at_ < 3) ui_.notice(notice_, std::min({1.0, (at - notice_at_) / 0.2, (3 - at + notice_at_) / 0.4}));
    }
    canvas_.end();
}

// ---- Páginas ----

Page &App::push(Page p) {
    p.opened = util::now_ns();
    if (p.fill) p.fill(p);
    pages_.push_back(std::make_unique<Page>(std::move(p)));
    return *pages_.back();
}
void App::pop() {
    if (pages_.size() < 2) return;
    closed_.push_back(std::move(pages_.back())), pages_.pop_back();
    refresh();
}
void App::refresh() {
    for (auto &p : pages_) if (p->fill) p->items.clear(), p->fill(*p), p->cursor = std::clamp(p->cursor, 0, std::max(0, static_cast<int>(p->items.size()) - 1));
}
void App::note(const std::string &text) { std::fprintf(stderr, "[lanzador] %s\n", text.c_str()); }

void App::message(const std::string &title, std::vector<std::string> body) {
    Page p;
    p.look = Page::Look::dialog, p.title = title, p.body = std::move(body);
    Item ok(tr(Text::close));
    ok.go = [this] { pop(); };
    p.items.push_back(ok);
    push(std::move(p));
}

void App::ask(const std::string &title, std::vector<std::string> body, const std::string &yes, std::function<void()> go, const std::string &no) {
    Page p;
    p.look = Page::Look::dialog, p.title = title, p.body = std::move(body);
    Item a(yes), b(no.empty() ? tr(Text::cancel) : no);
    a.go = [this, go = std::move(go)] { pop(), go(); }, b.go = [this] { pop(); };
    p.items = {a, b}, p.cursor = 1;  // lo que no cambia nada, señalado
    push(std::move(p));
}

void App::main_menu() {
    pages_.clear();
    Page p;
    p.look = Page::Look::menu;
    p.fill = [this](Page &q) { fill_main(q); };
    p.back = [this] { ask(tr(Text::m_quit), {tr(Text::quit_ask)}, tr(Text::yes), [this] { quit(); }, tr(Text::no)); };
    push(std::move(p));
    if (now() - menu_at_ < 0.1) pages_.back()->opened += 450'000'000;  // primero sube el logotipo
}

void App::fill_main(Page &p) {
    if (disc_ != DiscCheck::ok) {
        Item find(tr(Text::m_find_iso), tr(Text::help_find_iso));
        find.go = [this] { browse_disc(); };
        p.items.push_back(find);
    }
    if (!prepared()) {
        Item b(tr(Text::m_build), tr(Text::help_build));
        b.why = disc_reason(), b.go = [this] { build(); };
        p.items.push_back(b);
    }
    else if (disc_ == DiscCheck::ok) {
        read_saves();
        const bool any = std::any_of(entries_.begin(), entries_.end(), [](const auto &e) { return e.refusal == SaveEntry::Refusal::none; });
        Item go(tr(Text::m_continue), tr(Text::help_continue)), fresh(tr(Text::m_new), tr(Text::help_new)), load(tr(Text::m_load), tr(Text::help_load));
        if (!any) go.why = tr(entries_.empty() ? Text::why_no_saves : Text::why_no_compatible);
        if (entries_.empty()) load.why = tr(Text::why_no_saves);
        go.go = [this] { continue_last(); }, fresh.go = [this] { new_adventure(); }, load.go = [this] { load_page(); };
        if (p.items.empty() && p.cursor == 0 && !any && pages_.empty()) p.cursor = 1;
        p.items.insert(p.items.end(), {go, fresh, load});
    }
    Item u(tr(Text::m_updates), tr(Text::help_updates)), k(tr(Text::m_credits), tr(Text::help_credits)), o(tr(Text::m_options), tr(Text::help_options)), q(tr(Text::m_quit), tr(Text::help_quit));
    o.go = [this] { options(); }, q.go = [this] { pages_.front()->back(); };
    u.go = [this] { updates(); }, k.go = [this] { credits(); };
    if (updater_.state().step == Updater::Step::found) u.help = tr(Text::u_found, updater_.state().release.version);
    p.items.insert(p.items.end(), {o, u, k, q});
}

// ---- Entrada ----

Icons App::icons() const {
    switch (settings_.icons) {
    case IconChoice::xbox: return Icons::xbox;
    case IconChoice::playstation: return Icons::playstation;
    case IconChoice::nintendo: return Icons::nintendo;
    case IconChoice::keyboard: return Icons::keyboard;
    default: break;
    }
    if (!pad_last_) return Icons::keyboard;
    return brand_ == gfx::PadBrand::playstation ? Icons::playstation : brand_ == gfx::PadBrand::nintendo ? Icons::nintendo : Icons::xbox;
}

void App::input() {
    if (stage_ == Stage::loading) {  // solo se puede dejar de esperar
        bool skip = false;
        for (const gfx::Input &e : window_.take_input())
            if (e.kind == gfx::Input::Kind::key) pad_last_ = false, skip = skip || (e.code == VK_ESCAPE && !e.repeat);
        const std::uint16_t b = window_.pad(false).buttons, fresh = b & static_cast<std::uint16_t>(~held_);
        if (b) pad_last_ = true;
        held_ = b;
        if (Progress g; (skip || fresh & 8192) && preparing(g)) control_->skip_shaders = true;
        return;
    }
    const double at = now();
    for (const gfx::Input &e : window_.take_input()) {
        using Kind = gfx::Input::Kind;
        const bool typing = !pages_.empty() && pages_.back()->look == Page::Look::keyboard;
        if (e.kind == Kind::character) { if (e.code >= 32) character(static_cast<char32_t>(e.code)); continue; }
        if (e.kind != Kind::key) { mouse(e); continue; }
        pad_last_ = false;
        const auto nav = [&]() -> std::optional<Nav> {
            switch (e.code) {
            case VK_UP: return Nav::up;
            case VK_DOWN: return Nav::down;
            case VK_LEFT: return Nav::left;
            case VK_RIGHT: return Nav::right;
            case VK_RETURN: return Nav::accept;
            case VK_SPACE: return typing ? std::nullopt : std::optional(Nav::accept);
            case VK_ESCAPE: return Nav::back;
            case VK_BACK: return typing ? Nav::erase : Nav::back;
            case VK_TAB: return Nav::extra;
            case VK_F2: return Nav::start;
            case VK_PRIOR: return Nav::previous;
            case VK_NEXT: return Nav::next;
            default: return std::nullopt;
            }
        }();
        if (nav && (!e.repeat || *nav == Nav::up || *nav == Nav::down || *nav == Nav::left || *nav == Nav::right || *nav == Nav::erase)) act(*nav);
    }
    if (at - brand_at_ > 3) brand_at_ = at, brand_ = gfx::Window::connected_pad();
    const auto p = window_.pad(false);
    std::uint16_t b = p.buttons;
    if (p.left_y < 60) b |= 16;
    if (p.left_y > 196) b |= 64;
    if (p.left_x < 60) b |= 128;
    if (p.left_x > 196) b |= 32;
    static constexpr std::pair<std::uint16_t, Nav> map[] = {{16, Nav::up}, {64, Nav::down}, {128, Nav::left}, {32, Nav::right}, {16384, Nav::accept}, {8192, Nav::back}, {4096, Nav::extra}, {32768, Nav::erase}, {8, Nav::start}, {1024, Nav::previous}, {2048, Nav::next}};
    if (b) pad_last_ = true;
    const std::uint16_t fresh = b & static_cast<std::uint16_t>(~held_);
    if (b != held_) repeat_at_ = at + 0.42;
    held_ = b;
    const bool again = b && at >= repeat_at_;
    if (again) repeat_at_ = at + 0.085;
    for (const auto &[bit, nav] : map)
        if (fresh & bit || (again && b & bit && bit <= 128)) act(nav);
}

void App::act(Nav nav) {
    if (pages_.empty()) return;
    Page &p = *pages_.back();
    if (p.on_nav && p.on_nav(nav)) return;
    if (p.look == Page::Look::keyboard) {
        Keyboard &k = p.keyboard;
        const int rows = static_cast<int>(k.rows.size());
        const auto wide = [&](int r) { return static_cast<int>(k.rows[static_cast<std::size_t>(r)].size()); };
        const auto vertical = [&](int by) {  // las filas están centradas: se busca la tecla que queda encima o debajo
            const float middle = static_cast<float>(k.x) - static_cast<float>(wide(k.y) - 1) / 2;
            k.y = (k.y + by + rows) % rows, k.x = std::clamp(static_cast<int>(std::lround(middle + static_cast<float>(wide(k.y) - 1) / 2)), 0, wide(k.y) - 1);
        };
        switch (nav) {
        case Nav::up: return vertical(-1);
        case Nav::down: return vertical(1);
        case Nav::left: k.x = (k.x + wide(k.y) - 1) % wide(k.y); return;
        case Nav::right: k.x = (k.x + 1) % wide(k.y); return;
        case Nav::accept: if (letters(k.text) < k.most) k.text += k.rows[static_cast<std::size_t>(k.y)][static_cast<std::size_t>(k.x)]; return;
        case Nav::erase: while (!k.text.empty()) { const bool more = (static_cast<unsigned char>(k.text.back()) & 0xC0) == 0x80; k.text.pop_back(); if (!more) break; } return;
        case Nav::start: if (p.done) p.done(k.text); return;
        default: break;
        }
    }
    if (nav == Nav::back) {
        if (p.back) { const auto f = p.back; return f(); }
        return pop();
    }
    if (p.look == Page::Look::reading && (nav == Nav::up || nav == Nav::down || nav == Nav::previous || nav == Nav::next)) {
        p.cursor_y = std::max(0.0f, p.cursor_y) + (nav == Nav::up ? -76.0f : nav == Nav::down ? 76.0f : nav == Nav::previous ? -400.0f : 400.0f);
        return;
    }
    const int n = static_cast<int>(p.items.size());
    if (!n) return;
    const Item it = p.items[static_cast<std::size_t>(p.cursor)];  // copia: la acción puede rehacer la página
    switch (nav) {
    case Nav::up: p.cursor = (p.cursor + n - 1) % n; break;
    case Nav::down: p.cursor = (p.cursor + 1) % n; break;
    case Nav::previous: p.cursor = std::max(0, p.cursor - 5); break;
    case Nav::next: p.cursor = std::min(n - 1, p.cursor + 5); break;
    case Nav::left: if (it.change && it.why.empty()) it.change(-1); break;
    case Nav::right: if (it.change && it.why.empty()) it.change(1); break;
    case Nav::accept:
        if (!it.why.empty()) break;
        if (it.go) it.go();
        else if (it.change) it.change(1);
        break;
    default: break;
    }
}

void App::character(char32_t c) {
    if (pages_.empty() || pages_.back()->look != Page::Look::keyboard) return;
    Keyboard &k = pages_.back()->keyboard;
    if (letters(k.text) < k.most) k.text += letter(c);  // si el juego no la tiene, lo dirá al aceptar
}

void App::mouse(const gfx::Input &e) {
    if (pages_.empty()) return;
    Page &p = *pages_.back();
    const float x = static_cast<float>(e.x), y = static_cast<float>(e.y);
    if (e.kind == gfx::Input::Kind::wheel) return act(e.code > 0 ? Nav::up : Nav::down);
    if (e.kind == gfx::Input::Kind::click && e.code == 1) return act(Nav::back);
    const Page::Hit *found = nullptr;
    for (const auto &h : p.hits) if (x >= h.x0 && x < h.x1 && y >= h.y0 && y < h.y1) found = &h;
    if (!found) return;
    if (p.look == Page::Look::keyboard) p.keyboard.y = found->item / 100, p.keyboard.x = found->item % 100;
    else p.cursor = found->item;
    if (e.kind == gfx::Input::Kind::click) act(found->side < 0 ? Nav::left : found->side > 0 ? Nav::right : Nav::accept);
}

// ---- Guion de pruebas: las mismas acciones que el mando, y capturas de lo que se ve ----

std::string App::describe() {
    static constexpr const char *stages[] = {"arranque", "menu", "preparando", "jugando", "pausa"};
    std::string s = std::string("fase=") + stages[static_cast<int>(stage_)];
    if (stage_ == Stage::boot) return s;
    if (control_) s += " sesion=" + std::to_string(static_cast<int>(control_->phase()));
    if (Progress g; preparing(g)) s += " avance=\"" + g.label + "\" parte=" + std::to_string(g.part) + " \"" + g.detail + "\"";
    if (pages_.empty()) return s;
    const Page &p = *pages_.back();
    s += " paginas=" + std::to_string(pages_.size()) + " titulo=\"" + p.title + "\"";
    if (Progress g; p.progress && p.progress(g)) s += " avance=\"" + g.label + "\" parte=" + std::to_string(g.part) + " \"" + g.detail + "\"";
    if (p.look == Page::Look::keyboard) s += " texto=\"" + p.keyboard.text + "\"";
    for (const auto &b : p.body) s += " cuerpo=\"" + b.substr(0, 300) + "\"";
    if (!p.items.empty()) {
        const Item &it = p.items[static_cast<std::size_t>(p.cursor)];
        if (it.check >= 0) s += it.check ? " casilla=si" : " casilla=no";
        s += " opcion=\"" + it.label + "\" valor=\"" + it.value + "\" motivo=\"" + it.why + "\"";
        if (!it.detail.empty()) s += " detalle=\"" + it.detail + "\"";
    }
    return s;
}

void App::step_script() {
    if (now() < script_wait_) return;
    if (script_at_ == script_.size()) return quit();
    const std::string line = script_[script_at_];
    const auto space = line.find(' ');
    const std::string verb = line.substr(0, space), rest = space == std::string::npos ? "" : line.substr(space + 1);
    const auto number = [&](int by_default) { int v = by_default; std::from_chars(rest.data(), rest.data() + rest.size(), v); return v; };
    static const std::pair<const char *, Nav> navs[] = {{"arriba", Nav::up}, {"abajo", Nav::down}, {"izquierda", Nav::left}, {"derecha", Nav::right}, {"aceptar", Nav::accept}, {"atras", Nav::back}, {"extra", Nav::extra}, {"borrar", Nav::erase}, {"start", Nav::start}, {"anterior", Nav::previous}, {"siguiente", Nav::next}};
    for (const auto &[name, nav] : navs)
        if (verb == name) {
            for (int i = 0, n = number(1); i < n; ++i) act(nav);
            script_wait_ = now() + 0.02, ++script_at_;
            return;
        }
    if (verb == "ir") {  // señala la opción cuyo texto empieza así
        if (pages_.empty()) return std::printf("guion: no hay ninguna pagina abierta\n"), exit_ = 3, quit();
        auto &p = *pages_.back();
        const auto it = std::find_if(p.items.begin(), p.items.end(), [&](const Item &i) { return i.label.starts_with(rest); });
        if (it != p.items.end()) p.cursor = static_cast<int>(it - p.items.begin());
        else std::printf("guion: no hay ninguna opcion «%s»\n", rest.c_str()), exit_ = 3;
    } else if (verb == "hasta") {  // hasta MILISEGUNDOS TEXTO
        const auto s = rest.find(' ');
        if (!script_limit_) script_limit_ = now() + number(1000) / 1000.0;
        if (describe().find(rest.substr(s + 1)) == std::string::npos) {
            if (now() < script_limit_) return;
            std::printf("guion: no ha llegado «%s»: %s\n", rest.c_str(), describe().c_str()), exit_ = 3;
        }
        script_limit_ = 0;
    } else if (verb == "espera") script_wait_ = now() + number(0) / 1000.0;
    else if (verb == "escribe") for (std::size_t i = 0; i < rest.size();) {
        const unsigned char c = static_cast<unsigned char>(rest[i]);
        if (c < 0x80) character(c), ++i;
        else character(static_cast<char32_t>((c & 31) << 6 | (static_cast<unsigned char>(rest[i + 1]) & 63))), i += 2;
    }
    else if (verb == "captura") { if (!canvas_.capture(util::from_utf8(rest))) std::printf("guion: sin captura\n"), exit_ = 3; }
    else if (verb == "tamano") { unsigned w = 0, h = 0; if (std::sscanf(rest.c_str(), "%ux%u", &w, &h) == 2) window_.set_mode(gfx::Window::Mode::windowed, w, h); }
    else if (verb == "vueltas") turns_ = number(0) / 1000.0;  // milésimas de vuelta del fondo
    else if (verb == "pausa") pause_now();
    else if (verb == "saltar") { if (Progress g; preparing(g)) control_->skip_shaders = true; else std::printf("guion: no hay nada que saltar\n"), exit_ = 3; }
    else if (verb == "hablar") control_->talk();
    else if (verb == "juego") {  // lo que hay en pantalla en el juego, sin la interfaz: solo en la pausa
        auto g = control_ ? control_->game() : session::Game{};
        for (auto &q : g.picture) q |= 0xFF000000u;
        if (g.width) Canvas::encode(util::from_utf8(rest), g.picture.data(), g.width, g.height, g.width, g.height);
        std::printf("juego: jugando=%d heroe=%s nivel=%d segundos=%lld zona=%d ancho=%d modificada=%d imagen=%dx%d\n", g.playing, g.hero.c_str(), g.level, static_cast<long long>(g.seconds), g.area, g.wide, g.modified, g.width, g.height);
    }
    else if (verb == "fichero") script_file_ = rest;
    else if (verb == "disco") use_disc(util::from_utf8(rest));
    else if (verb == "informa") std::printf("%s\n", describe().c_str());
    else if (verb == "salir") return quit();
    else std::printf("guion: no se conoce «%s»\n", line.c_str()), exit_ = 3;
    std::fflush(stdout);
    ++script_at_;
}

}
