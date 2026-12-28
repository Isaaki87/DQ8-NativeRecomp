// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launcher/ui.hpp"
#include "launcher/language.hpp"

#include <algorithm>
#include <cmath>

namespace alchemy::launcher {

void Ui::size(int width, int height) {
    w_ = static_cast<float>(width), h_ = static_cast<float>(height);
    const float u = std::min(h_ / 1080, w_ / 1340);
    if (u != u_) u_ = u, help_text_.clear(), help_lines_.clear();
}

float Ui::text(float x, float y, float size, Color c, std::string_view s, Align a, bool shadow) {
    if (shadow) canvas_.text(x * u_ + std::max(1.0f, 2 * u_), y * u_ + std::max(1.0f, 2 * u_), size * u_, {0, 0, 0, 0.65f * c.a}, s, a);
    return canvas_.text(x * u_, y * u_, size * u_, c, s, a) / u_;
}

std::vector<std::string> Ui::wrap(std::string_view s, float size, float width) {
    std::vector<std::string> out;
    for (std::size_t a = 0; a <= s.size();) {
        const std::size_t end = std::min(s.find('\n', a), s.size());
        std::string line;
        for (std::size_t b = a; b < end;) {
            const std::size_t c = std::min(s.find(' ', b), end);
            const std::string more = line.empty() ? std::string(s.substr(b, c - b)) : line + " " + std::string(s.substr(b, c - b));
            if (!line.empty() && canvas_.measure(size * u_, more) > width * u_) out.push_back(std::move(line)), line = s.substr(b, c - b);
            else line = more;
            b = c + 1;
        }
        out.push_back(std::move(line));
        a = end + 1;
    }
    return out;
}

// Azul noche translúcido, doble filete de oro y volutas en las esquinas.
void Ui::panel(float x, float y, float w, float h) {
    const Theme &t = theme_;
    const float u = u_;
    const auto r = [&](float v) { return std::round(v * u); };
    const float px = r(x), py = r(y), pw = r(w), ph = r(h), thick = std::max(2.0f, r(3)), thin = std::max(1.0f, r(1.2f)), in = r(9);
    canvas_.shape(Shape::glow, px - pw * 0.12f, py - ph * 0.10f, pw * 1.24f, ph * 1.24f, {0, 0, 0, 0.5f});
    canvas_.gradient(px, py, pw, ph, t.panel_top, t.panel_bottom);
    const auto frame = [&](float d, float k, Color top, Color bottom) {
        canvas_.fill(px + d, py + d, pw - 2 * d, k, top), canvas_.fill(px + d, py + ph - d - k, pw - 2 * d, k, bottom);
        canvas_.gradient(px + d, py + d, k, ph - 2 * d, top, bottom), canvas_.gradient(px + pw - d - k, py + d, k, ph - 2 * d, top, bottom);
    };
    frame(-thin, thin, {0, 0, 0, 0.8f}, {0, 0, 0, 0.8f});
    frame(0, thick, t.gold_light, t.gold);
    frame(thick, thin, t.gold_dark, t.gold_dark);
    frame(in, thin, t.gold.with(0.55f), t.gold.with(0.35f));
    const float c = r(74), o = r(-6);
    for (int k = 0; k < 4; ++k) {
        const bool right = k & 1, low = k & 2;
        const float cx = right ? px + pw - o - c : px + o, cy = low ? py + ph - o - c : py + o, s = std::max(1.0f, r(1.6f));
        canvas_.shape(Shape::corner, cx + s, cy + s, c, c, {0, 0, 0, 0.7f}, right, low);
        canvas_.shape(Shape::corner, cx, cy, c, c, low ? t.gold : mix(t.gold, t.gold_light, 0.6f), right, low);
    }
}

void Ui::dagger(float x, float y, double now) {
    const float s = 56, bob = static_cast<float>(std::sin(now * 4.2)) * 3;
    x += bob, y -= s / 2;
    canvas_.shape(Shape::dagger_blade, x * u_ + 2 * u_, y * u_ + 3 * u_, s * u_, s * u_, {0, 0, 0, 0.6f}), canvas_.shape(Shape::dagger_grip, x * u_ + 2 * u_, y * u_ + 3 * u_, s * u_, s * u_, {0, 0, 0, 0.6f});
    canvas_.shape(Shape::dagger_blade, x * u_, y * u_, s * u_, s * u_, theme_.blade), canvas_.shape(Shape::dagger_grip, x * u_, y * u_, s * u_, s * u_, theme_.grip);
}

void Ui::list(Page &p, double now, float x, float y, float w, float h, bool top) {
    const Theme &t = theme_;
    const bool menu = p.look == Page::Look::menu, saves = p.look == Page::Look::saves;
    const int n = static_cast<int>(p.items.size());
    if (!n) return;
    const float row = saves ? 124 : menu ? std::min(60.0f, h / static_cast<float>(n)) : p.look == Page::Look::dialog ? 58 : std::clamp(h / static_cast<float>(n), 52.0f, 62.0f), size = menu ? std::min(35.0f, row * 0.62f) : 31;
    p.cursor = std::clamp(p.cursor, 0, n - 1);
    // La fila elegida, siempre a la vista; el cursor y la lista se deslizan hasta su sitio.
    const float all = row * static_cast<float>(n), want_y = row * static_cast<float>(p.cursor);
    const float most = std::max(0.0f, all - h), want = std::clamp(want_y - (h - row) / 2, 0.0f, most);
    if (p.cursor_y < 0) p.cursor_y = want_y, p.scroll = want;
    p.cursor_y += (want_y - p.cursor_y) * 0.35f, p.scroll += (want - p.scroll) * 0.25f;
    if (std::abs(want - p.scroll) < 0.5f) p.scroll = want;
    if (most > 0) canvas_.clip((x - 60) * u_, y * u_, (w + 120) * u_, h * u_);
    const float pulse = 0.85f + 0.15f * static_cast<float>(std::sin(now * 3));
    if (top || p.look != Page::Look::dialog) {
        const float sy = y + p.cursor_y - p.scroll, mid = w * 0.4f;
        const Color c = t.selection.with(top ? pulse : 0.4f), none = c.with(0);
        canvas_.across(x * u_, (sy + 3) * u_, mid * u_, (row - 6) * u_, none, c), canvas_.across((x + mid) * u_, (sy + 3) * u_, (w - mid) * u_, (row - 6) * u_, c, none);
        const Color line = t.gold_light.with(0.55f), clear = line.with(0);
        for (const float ly : {sy + 3, sy + row - 4}) canvas_.across(x * u_, ly * u_, mid * u_, std::max(1.0f, 1.2f * u_), clear, line), canvas_.across((x + mid) * u_, ly * u_, (w - mid) * u_, std::max(1.0f, 1.2f * u_), line, clear);
    }
    p.hits.clear();
    for (int i = 0; i < n; ++i) {
        const Item &it = p.items[static_cast<std::size_t>(i)];
        const float ry = y + row * static_cast<float>(i) - p.scroll, base = saves ? ry + 48 : ry + row / 2 + size * 0.34f;
        if (ry + row < y - 1 || ry > y + h + 1) continue;
        const bool here = i == p.cursor, off = !it.why.empty();
        const Color c = off ? t.text_dim.with(here ? 1 : 0.75f) : here ? t.text_selected : it.danger ? t.warning : t.text;
        if (saves) {
            const float ph = row - 20, pw = ph * 16 / 9, tx = x + 56 + pw + 26;
            canvas_.fill((x + 55) * u_, (ry + 9) * u_, (pw + 2) * u_, (ph + 2) * u_, t.gold.with(here ? 1 : 0.5f));
            canvas_.fill((x + 56) * u_, (ry + 10) * u_, pw * u_, ph * u_, {0.02f, 0.03f, 0.07f, 1});
            if (it.picture) {
                const float a = static_cast<float>(it.picture.width) / static_cast<float>(it.picture.height), dw = std::min(pw, ph * a), dh = dw / a;
                canvas_.picture(it.picture, (x + 56 + (pw - dw) / 2) * u_, (ry + 10 + (ph - dh) / 2) * u_, dw * u_, dh * u_, off ? 0.35f : 1);
            } else canvas_.shape(Shape::flourish, (x + 56 + pw * 0.2f) * u_, (ry + 10 + ph * 0.3f) * u_, pw * 0.6f * u_, ph * 0.4f * u_, t.gold.with(0.6f));
            text(tx, base, 31, c, it.label), text(tx, base + 40, 24, t.text_dim, it.detail);
            text(x + w - 30, base, 26, off ? t.text_dim : t.text, it.value, Align::right);
            if (!it.note.empty()) text(x + w - 30, base + 40, 22, t.warning, it.note, Align::right);
            p.hits.push_back({x * u_, ry * u_, (x + w) * u_, (ry + row) * u_, i, 0});
            continue;
        }
        if (it.value.empty() && !it.change) {
            if (it.check >= 0) {
                const float s = 30, bx = x + w / 2 - canvas_.measure(size * u_, it.label) / u_ / 2 - 24, by = ry + row / 2 - s / 2;
                canvas_.fill(bx * u_, by * u_, s * u_, s * u_, t.gold), canvas_.fill((bx + 2) * u_, (by + 2) * u_, (s - 4) * u_, (s - 4) * u_, {0.03f, 0.05f, 0.11f, 1});
                if (it.check) canvas_.shape(Shape::check, bx * u_, by * u_, s * u_, s * u_, t.gold_light);
                text(x + w / 2 + 22, base, size, c, it.label, Align::center);
            } else if (menu || p.look == Page::Look::dialog) text(x + w / 2, base, size, c, it.label, Align::center);
            else text(x + 62, base, size, c, it.label);
            p.hits.push_back({x * u_, ry * u_, (x + w) * u_, (ry + row) * u_, i, 0});
            continue;
        }
        text(x + 62, base, size, c, it.label);
        const float vx = x + w - 40 - 170, vw = canvas_.measure(size * u_, it.value) / u_, half = std::max(vw / 2, 90.0f) + 24;
        const bool arrows = it.change && !off;
        const float cx = std::min(vx, x + w - 40 - half);
        text(arrows ? cx : x + w - 40, base, size, off ? c : here ? t.gold_light : t.text, it.value, arrows ? Align::center : Align::right);
        p.hits.push_back({x * u_, ry * u_, (x + w) * u_, (ry + row) * u_, i, 0});
        if (arrows) {
            const float ay = ry + row / 2 - 10;
            canvas_.shape(Shape::arrow_left, (cx - half - 10) * u_, ay * u_, 20 * u_, 20 * u_, t.gold.with(here ? 1 : 0.45f)), canvas_.shape(Shape::arrow_right, (cx + half - 10) * u_, ay * u_, 20 * u_, 20 * u_, t.gold.with(here ? 1 : 0.45f));
            p.hits.push_back({(cx - half - 24) * u_, ry * u_, (cx - half + 24) * u_, (ry + row) * u_, i, -1}), p.hits.push_back({(cx + half - 24) * u_, ry * u_, (cx + half + 24) * u_, (ry + row) * u_, i, 1});
        }
    }
    if (most > 0) {
        canvas_.clip(0, 0, 0, 0);
        const float bh = h * h / all;
        canvas_.fill((x + w - 6) * u_, y * u_, 3 * u_, h * u_, t.gold.with(0.2f)), canvas_.fill((x + w - 7) * u_, (y + (h - bh) * p.scroll / most) * u_, 5 * u_, bh * u_, t.gold);
    }
    if (top) {
        const float sy = y + p.cursor_y - p.scroll + row / 2;
        float dx = x + 2;
        const Item &it = p.items[static_cast<std::size_t>(p.cursor)];
        if ((menu || p.look == Page::Look::dialog) && it.value.empty() && !it.change) dx = std::max(x + 2, x + w / 2 - canvas_.measure(size * u_, it.label) / u_ / 2 - (it.check >= 0 ? 100 : 78));
        dagger(dx, sy, now);
    }
}

void Ui::grid(Page &p, double now, float x, float y, float w, bool top) {
    const Theme &t = theme_;
    Keyboard &k = p.keyboard;
    const float cell = 66, bx = x + w / 2 - static_cast<float>(k.most) * 27;
    std::size_t at = 0;
    for (int i = 0; i < k.most; ++i) {
        std::string letter;
        if (at < k.text.size()) { const std::size_t from = at++; while (at < k.text.size() && (static_cast<unsigned char>(k.text[at]) & 0xC0) == 0x80) ++at; letter = k.text.substr(from, at - from); }
        const float lx = bx + static_cast<float>(i) * 54;
        canvas_.fill(lx * u_, (y + 58) * u_, 44 * u_, 3 * u_, letter.empty() ? t.gold_dark : t.gold_light);
        text(lx + 22, y + 48, 46, t.text_selected, letter, Align::center);
    }
    y += 92;
    p.hits.clear();
    for (std::size_t r = 0; r < k.rows.size(); ++r)
        for (std::size_t c = 0; c < k.rows[r].size(); ++c) {
            const float width = static_cast<float>(k.rows[r].size()) * cell, kx = x + (w - width) / 2 + static_cast<float>(c) * cell, ky = y + static_cast<float>(r) * 58;
            const bool here = top && k.y == static_cast<int>(r) && k.x == static_cast<int>(c);
            if (here) canvas_.shape(Shape::glow, (kx - 14) * u_, (ky - 12) * u_, (cell + 28) * u_, 82 * u_, t.gold_light.with(0.55f + 0.1f * static_cast<float>(std::sin(now * 3)))), canvas_.shape(Shape::ring, (kx + cell / 2 - 29) * u_, ky * u_, 58 * u_, 58 * u_, t.gold);
            text(kx + cell / 2, ky + 41, 36, here ? t.text_selected : t.text, k.rows[r][c], Align::center);
            p.hits.push_back({kx * u_, ky * u_, (kx + cell) * u_, (ky + 58) * u_, static_cast<int>(r * 100 + c), 0});
        }
}

void Ui::bar(const Progress &g, float x, float y, float w, double now) {
    const Theme &t = theme_;
    text(x, y, 29, t.text, g.label);
    if (g.part >= 0) { char s[8]; std::snprintf(s, sizeof s, "%d %%", static_cast<int>(g.part * 100)); text(x + w, y, 29, t.gold_light, s, Align::right); }
    canvas_.fill((x - 2) * u_, (y + 18) * u_, (w + 4) * u_, 20 * u_, t.gold_dark), canvas_.fill(x * u_, (y + 20) * u_, w * u_, 16 * u_, {0.02f, 0.03f, 0.08f, 1});
    if (g.part >= 0) canvas_.across(x * u_, (y + 20) * u_, w * static_cast<float>(std::min(g.part, 1.0)) * u_, 16 * u_, t.gold, t.gold_light);
    else {  // no se sabe cuánto falta: una luz que va y viene, no un porcentaje
        const float s = w * 0.22f, at = (w - s) * (0.5f - 0.5f * static_cast<float>(std::cos(now * 1.8)));
        canvas_.across((x + at) * u_, (y + 20) * u_, s / 2 * u_, 16 * u_, t.gold.with(0), t.gold_light), canvas_.across((x + at + s / 2) * u_, (y + 20) * u_, s / 2 * u_, 16 * u_, t.gold_light, t.gold.with(0));
    }
    if (!g.detail.empty()) text(x, y + 72, 23, t.text_dim, g.detail);
}

void Ui::hint(float &x, float y, Icons icons, Nav nav, const std::string &label) {
    const Theme &t = theme_;
    x -= canvas_.measure(25 * u_, label) / u_;
    text(x, y, 25, t.text, label);
    x -= 10;
    static constexpr float s = 36;
    if (icons == Icons::keyboard) {
        const char *key = nav == Nav::accept ? "↵" : nav == Nav::back ? "Esc" : nav == Nav::erase ? "←" : nav == Nav::extra ? "Tab" : nav == Nav::start ? "F2" : "◄ ►";
        const bool arrow = nav == Nav::left, enter = nav == Nav::accept, erase = nav == Nav::erase;
        const float w = arrow ? 62 : enter ? 74 : std::max(s, canvas_.measure(21 * u_, key) / u_ + 20);
        x -= w;
        canvas_.fill(x * u_, (y - 27) * u_, w * u_, s * u_, t.gold), canvas_.fill((x + 1.5f) * u_, (y - 25.5f) * u_, (w - 3) * u_, (s - 3) * u_, {0.05f, 0.07f, 0.15f, 1});
        if (arrow) canvas_.shape(Shape::arrow_left, (x + 8) * u_, (y - 18) * u_, 19 * u_, 19 * u_, t.text), canvas_.shape(Shape::arrow_right, (x + 35) * u_, (y - 18) * u_, 19 * u_, 19 * u_, t.text);
        else if (erase) canvas_.shape(Shape::arrow_left, (x + 8) * u_, (y - 18) * u_, 19 * u_, 19 * u_, t.text);
        else if (enter) text(x + w / 2, y - 2, 19, t.text, language() == Language::spanish ? "Intro" : language() == Language::german ? "Eing." : language() == Language::french ? "Entrée" : language() == Language::italian ? "Invio" : "Enter", Align::center, false);
        else text(x + w / 2, y - 2, 21, t.text, key, Align::center, false);
    } else if (nav == Nav::left) {
        x -= 48;
        canvas_.shape(Shape::arrow_left, x * u_, (y - 20) * u_, 22 * u_, 22 * u_, t.text), canvas_.shape(Shape::arrow_right, (x + 24) * u_, (y - 20) * u_, 22 * u_, 22 * u_, t.text);
    } else {
        x -= s;
        const float bx = x * u_, by = (y - 27) * u_, bs = s * u_;
        const int b = nav == Nav::accept ? 0 : nav == Nav::back ? 1 : nav == Nav::erase ? 2 : nav == Nav::extra ? 3 : 4;  // abajo, derecha, izquierda, arriba, start
        canvas_.shape(Shape::disc, bx, by, bs, bs, {0.06f, 0.07f, 0.11f, 1}), canvas_.shape(Shape::ring, bx, by, bs, bs, t.gold);
        if (icons == Icons::playstation && b < 4) {
            static constexpr Shape shapes[] = {Shape::cross, Shape::circle, Shape::square, Shape::triangle};
            static constexpr Color colors[] = {{0.55f, 0.70f, 1, 1}, {1, 0.45f, 0.42f, 1}, {0.95f, 0.60f, 0.85f, 1}, {0.45f, 0.88f, 0.70f, 1}};
            canvas_.shape(shapes[b], bx, by, bs, bs, colors[b]);
        } else {
            static constexpr const char *xbox[] = {"A", "B", "X", "Y", "≡"}, *nintendo[] = {"B", "A", "Y", "X", "+"};
            static constexpr Color colors[] = {{0.50f, 0.85f, 0.35f, 1}, {0.95f, 0.38f, 0.32f, 1}, {0.40f, 0.65f, 1, 1}, {0.98f, 0.80f, 0.25f, 1}, {0.9f, 0.9f, 0.9f, 1}};
            text(x + s / 2, y - 0.5f, 24, icons == Icons::xbox ? colors[b] : Color{0.95f, 0.95f, 0.95f, 1}, icons == Icons::xbox ? xbox[b] : icons == Icons::nintendo ? nintendo[b] : "≡", Align::center, false);
        }
    }
    x -= 34;
}

void Ui::help(Page &p, float x, float y, float w) {
    if (p.items.empty()) return;
    const Item &it = p.items[static_cast<std::size_t>(std::clamp(p.cursor, 0, static_cast<int>(p.items.size()) - 1))];
    const std::string &s = it.why.empty() ? it.help : it.why;
    if (s != help_text_ || w != help_width_) help_text_ = s, help_width_ = w, help_lines_ = wrap(s, 25, w);
    for (const auto &line : help_lines_) text(x + w / 2, y, 25, it.why.empty() ? theme_.text : theme_.warning, line, Align::center), y += 33;
}

void Ui::draw(Page &p, double now, Icons icons, bool top) {
    const Theme &t = theme_;
    const double age = now - static_cast<double>(p.opened) / 1e9, in = t.fade > 0 ? std::clamp(age / t.fade, 0.0, 1.0) : 1, ease = 1 - (1 - in) * (1 - in);
    const float W = w_ / u_, H = h_ / u_, drop = static_cast<float>((1 - ease) * t.slide);
    canvas_.opacity(static_cast<float>(ease));
    using Look = Page::Look;
    if (p.look == Look::menu) {
        const float w = 640, y = H * t.menu_top, n = static_cast<float>(p.items.size()), h = std::min(n * 60, H - y - 158);
        panel((W - w) / 2, y + drop, w, h + 36);
        list(p, now, (W - w) / 2 + 22, y + 18 + drop, w - 44, h, top);
        if (top) help(p, W / 2 - 560, y + h + 74, 1120);
    } else if (p.look == Look::dialog) {
        const float w = std::min(p.width == Page().width ? 940.0f : p.width, W - 40);
        canvas_.fill(0, 0, w_, h_, {0, 0, 0, 0.45f});
        if (p.lines_for != u_) p.lines.clear(), p.lines_for = u_;
        if (p.lines.empty()) for (const auto &b : p.body) for (auto &l : wrap(b, 28, w - 120)) p.lines.push_back(std::move(l));
        Progress g;
        const bool working = p.progress && p.progress(g);
        const float text_h = static_cast<float>(p.lines.size()) * 38, list_h = static_cast<float>(p.items.size()) * 58, title = p.title.empty() ? 0 : 64, h = 56 + title + text_h + (working ? 124 : 0) + (p.items.empty() ? 0 : list_h + 22), x = (W - w) / 2;
        float y = (H - h) / 2 + drop;
        panel(x, y, w, h);
        y += 28;
        if (title) text(W / 2, y + 40, 38, t.title, p.title, Align::center), y += title;
        for (const auto &l : p.lines) y += 38, text(W / 2, y - 8, 28, t.text, l, Align::center);
        if (working) bar(g, x + 60, y + 40, w - 120, now), y += 124;
        list(p, now, x + 40, y + 18, w - 80, list_h, top);
        if (top) help(p, x, (H + h) / 2 + 46, w);
    } else {
        const float w = std::min(p.width, W - 60), x = (W - w) / 2, y = 96 + drop, bottom = 212, room = H - 96 - bottom;
        float h = room;
        if (p.look == Look::list) h = std::min(room, 128 + 58.0f * static_cast<float>(p.items.size()) + 24);
        panel(x, y, w, h);
        text(W / 2, y + 62, 42, t.title, p.title, Align::center);
        canvas_.shape(Shape::flourish, (W / 2 - 230) * u_, (y + 72) * u_, 460 * u_, 30 * u_, t.gold);
        if (p.look == Look::keyboard) grid(p, now, x + 40, y + 116, w - 80, top);
        else if (p.look == Look::reading) {
            if (p.lines_for != u_) p.lines.clear(), p.lines_for = u_;
            if (p.lines.empty()) for (const auto &b : p.body) for (auto &l : wrap(b, 27, w - 140)) p.lines.push_back(std::move(l));
            const float list_h = static_cast<float>(p.items.size()) * 58, lh = h - 140 - (p.items.empty() ? 0 : list_h + 16), all = static_cast<float>(p.lines.size()) * 38;
            const float most = std::max(0.0f, all - lh);
            p.cursor_y = std::clamp(p.cursor_y, 0.0f, most), p.scroll += (p.cursor_y - p.scroll) * 0.3f;
            const float ty = y + 118, keep = p.cursor_y;
            canvas_.clip(x * u_, ty * u_, w * u_, lh * u_);
            for (std::size_t i = 0; i < p.lines.size(); ++i) {
                const std::string &l = p.lines[i];
                const bool head = l.starts_with("# ");
                const float ly = ty + 30 + static_cast<float>(i) * 38 - p.scroll;
                if (ly > ty - 40 && ly < ty + lh + 40) text(x + 70, ly, head ? 31 : 27, head ? t.title : t.text, head ? std::string_view(l).substr(2) : std::string_view(l));
            }
            canvas_.clip(0, 0, 0, 0);
            if (most > 0) canvas_.fill((x + w - 34) * u_, ty * u_, 3 * u_, lh * u_, t.gold.with(0.2f)), canvas_.fill((x + w - 35) * u_, (ty + (lh - lh * lh / all) * p.scroll / most) * u_, 5 * u_, lh * lh / all * u_, t.gold);
            const float s = p.scroll;
            p.cursor_y = -1, list(p, now, x + 40, y + h - list_h - 20, w - 80, list_h, top), p.cursor_y = keep, p.scroll = s;
        } else {
            Progress g;
            float ly = y + 116;
            if (p.progress && p.progress(g)) bar(g, x + 60, ly + 24, w - 120, now), ly += 124;
            list(p, now, x + 30, ly, w - 60, y + h - ly - 22, top);
        }
        if (top && p.look != Look::keyboard) help(p, x + 20, y + h + 50, w - 40);
    }
    if (top) {
        float x = W - 44;
        const float y = H - 34;
        const Item *it = p.items.empty() || p.look == Look::keyboard ? nullptr : &p.items[static_cast<std::size_t>(std::clamp(p.cursor, 0, static_cast<int>(p.items.size()) - 1))];
        if (p.look != Look::menu || p.back) hint(x, y, icons, Nav::back, tr(Text::h_back));
        if (p.look == Look::keyboard) hint(x, y, icons, Nav::start, tr(Text::h_done)), (p.keyboard.most < 9 && p.keyboard.rows[0].size() > 3 ? hint(x, y, icons, Nav::extra, tr(Text::h_shift)) : void()), hint(x, y, icons, Nav::erase, tr(Text::h_erase));
        if (p.look == Look::keyboard || (it && it->go && it->why.empty())) hint(x, y, icons, Nav::accept, tr(Text::h_accept));
        if (it && it->change && it->why.empty()) hint(x, y, icons, Nav::left, tr(Text::h_change));
    }
    canvas_.opacity(1);
}

void Ui::picture_logo(const Picture &logo, double alpha, float center_y) {
    if (alpha <= 0) return;
    const Theme &t = theme_;
    canvas_.opacity(static_cast<float>(alpha));
    const float most_h = h_ * t.logo_height * (center_y >= 0 ? 1.35f : 1), most_w = w_ * t.logo_width * (center_y >= 0 ? 1.25f : 1);
    if (logo) {
        const float a = static_cast<float>(logo.width) / static_cast<float>(logo.height), w = std::min(most_w, most_h * a), h = w / a, x = (w_ - w) / 2, y = center_y >= 0 ? h_ * center_y - h / 2 : h_ * t.logo_top + (most_h - h) / 2;
        canvas_.shape(Shape::glow, x - w * 0.12f, y - h * 0.1f, w * 1.24f, h * 1.2f, {0.02f, 0.02f, 0.05f, 0.55f});
        canvas_.picture(logo, x, y, w, h);
    } else {  // sin logotipo: un rótulo propio
        const float y = (center_y >= 0 ? h_ * center_y : h_ * t.logo_top + most_h / 2) / u_, cx = w_ / u_ / 2;
        text(cx, y - 10, 78, t.gold_light, "DQ8", Align::center), text(cx, y + 56, 44, t.text, "Native Recomp", Align::center);
        canvas_.shape(Shape::flourish, (cx - 260) * u_, (y + 76) * u_, 520 * u_, 34 * u_, t.gold);
    }
    canvas_.opacity(1);
}

void Ui::footer(const std::string &version) { text(44, h_ / u_ - 34, 22, theme_.text.with(0.62f), version); }

void Ui::notice(const std::string &s, double alpha) {
    if (alpha <= 0 || s.empty()) return;
    canvas_.opacity(static_cast<float>(alpha));
    const float w = std::min(1000.0f, w_ / u_ - 80);
    const auto lines = wrap(s, 27, w - 90);
    float widest = 0;
    for (const auto &l : lines) widest = std::max(widest, canvas_.measure(27 * u_, l) / u_);
    const float pw = widest + 90, h = static_cast<float>(lines.size()) * 36 + 40, x = (w_ / u_ - pw) / 2;
    panel(x, 40, pw, h);
    float y = 40 + 44;
    for (const auto &l : lines) text(w_ / u_ / 2, y, 27, theme_.text, l, Align::center), y += 36;
    canvas_.opacity(1);
}

void Ui::fps(const std::string &s) {
    const float w = canvas_.measure(26 * u_, s) / u_ + 28;
    canvas_.fill(16 * u_, 14 * u_, w * u_, 40 * u_, {0, 0, 0, 0.55f}), text(30, 43, 26, theme_.gold_light, s);
}

}
