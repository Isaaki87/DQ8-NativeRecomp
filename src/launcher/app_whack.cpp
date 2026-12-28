// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Trucos: la API de WHACK (docs/WHACK.md) con opciones. Los límites y los rechazos son los suyos; aquí no se decide ninguno.
#include "launcher/app.hpp"

#include <algorithm>

namespace alchemy::launcher {
namespace {
constexpr const char *kPeople[] = {"heroe", "yangus", "jessica", "angelo"};
constexpr Text kSkills[4][5] = {{Text::w_swords, Text::w_spears, Text::w_boomerangs, Text::w_fists, Text::w_courage}, {Text::w_axes, Text::w_clubs, Text::w_scythes, Text::w_fists, Text::w_humanity},
                                {Text::w_knives, Text::w_whips, Text::w_staves, Text::w_fists, Text::w_appeal}, {Text::w_swords, Text::w_bows, Text::w_staves, Text::w_fists, Text::w_charisma}};
std::optional<std::int64_t> value_of(const session::Game &g, const std::string &key) {
    for (const auto &[k, v] : g.values) if (k == key) return v;
    return {};
}
}

void App::whack(const std::string &text) {
    session::Order o;
    o.kind = session::Order::Kind::whack, o.whack = {text};
    order(std::move(o));
}

void App::whack_number(const std::string &label, const std::string &key, const std::string &limits) {
    Page p;
    p.look = Page::Look::keyboard, p.title = label + " · " + limits, p.width = 1040;
    p.keyboard.rows = {{"7", "8", "9"}, {"4", "5", "6"}, {"1", "2", "3"}, {"0"}}, p.keyboard.most = 8;
    p.done = [this, key](const std::string &text) {
        if (text.empty()) return;
        pop();
        whack(key + "=" + text);
    };
    push(std::move(p));
}

void App::cheats() {
    Page p;
    p.fill = [this](Page &q) {
        q.title = tr(Text::z_cheats);
        const auto open = [&](Text t, Text help, std::function<void()> go) { Item i(tr(t), tr(help)); i.go = std::move(go); q.items.push_back(i); };
        open(Text::w_editor, Text::w_editor_help, [this] { cheats_editor(); });
        const auto &c = game_.cheats;
        const auto toggle = [&](Text t, Text help, const char *key, bool on, bool hooks) {
            Item i(tr(t), tr(help));
            i.value = tr(on ? Text::on : Text::off);
            if (hooks && !game_.hooks) i.why = tr(Text::w_engine);
            i.change = [this, key, on](int) { whack(std::string(key) + (on ? "=no" : "=si")); };
            q.items.push_back(i);
        };
        toggle(Text::w_hp, Text::w_hp_help, "hp-infinito", c.infinite_hp, true), toggle(Text::w_mp, Text::w_mp_help, "mp-infinito", c.infinite_mp, false);
        toggle(Text::w_tension, Text::w_tension_help, "tension-maxima", c.max_tension, false), toggle(Text::w_one, Text::w_one_help, "un-golpe", c.one_hit, true);
        const auto times = [&](Text t, const char *key, int now) {
            static constexpr int steps[] = {1, 2, 3, 5, 10};
            Item i(tr(t), tr(Text::w_times_help));
            i.value = "×" + std::to_string(now);
            if (!game_.hooks) i.why = tr(Text::w_engine);
            const int at = static_cast<int>(std::find(steps, steps + 5, now) - steps);
            i.change = [this, key, at](int by) { whack(std::string(key) + "=" + std::to_string(steps[(at + by + 5) % 5])); };
            q.items.push_back(i);
        };
        times(Text::w_xp, "multiplicar-exp", c.experience), times(Text::w_gold, "multiplicar-oro", c.gold);
        toggle(Text::w_peace, Text::w_peace_help, "sin-encuentros", c.no_encounters, false);
    };
    push(std::move(p));
}

void App::cheats_editor() {
    Page p;
    p.fill = [this](Page &q) {
        q.title = tr(Text::w_editor);
        const auto number = [&](const std::string &label, const std::string &key, const std::string &limits) {
            Item i(label, limits);
            const auto v = value_of(game_, key);
            i.value = v ? std::to_string(*v) : "–";
            if (!v) i.why = tr(Text::z_not_now);
            i.go = [this, label, key, limits] { whack_number(label, key, limits); };
            q.items.push_back(i);
        };
        const std::string names[] = {game_.hero.empty() ? tr(Text::w_hero) : game_.hero, "Yangus", "Jessica", "Angelo"};
        number(tr(Text::r_gold), "oro", tr(Text::w_limits, "0", "99999999")), number(tr(Text::r_tokens), "fichas", tr(Text::w_limits, "0", "99999999"));
        for (int i = 0; i < 4; ++i) number(std::string(tr(Text::r_experience)) + ": " + names[i], std::string("exp.") + kPeople[i], tr(Text::w_xp_limits));
        for (int i = 0; i < 4; ++i) {
            Item s(std::string(tr(Text::w_skills)) + ": " + names[i], tr(Text::w_skills_help));
            s.go = [this, i, name = names[i]] {
                Page b;
                b.width = 900;
                b.fill = [this, i, name](Page &r) {
                    r.title = name;
                    for (int k = 0; k < 5; ++k) {
                        const std::string key = std::string("habilidad.") + kPeople[i] + "." + std::to_string(k + 1), label = tr(kSkills[i][k]), limits = tr(Text::w_limits, "0", "100");
                        const auto v = value_of(game_, key);
                        Item e(label, limits);
                        e.value = v ? std::to_string(*v) : "–", e.go = [this, label, key, limits] { whack_number(label, key, limits); };
                        r.items.push_back(e);
                    }
                };
                push(std::move(b));
            };
            q.items.push_back(s);
        }
    };
    push(std::move(p));
}

}
