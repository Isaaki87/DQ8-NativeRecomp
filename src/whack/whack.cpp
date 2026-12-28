// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "whack/whack.hpp"
#include "launch/dq8_pal.hpp"
#include "whack/hooks.hpp"
#include "whack/pal.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <stdexcept>

namespace alchemy::whack {
namespace {

constexpr std::array<std::string_view, pal::kCharacters> kNames{"heroe", "yangus", "jessica", "angelo"};
constexpr std::uint32_t kRamBytes = 32u << 20;

template <class T> T get(const std::uint8_t *ram, std::uint32_t at) {
    T v;
    std::memcpy(&v, ram + (at & (kRamBytes - 1)), sizeof v);
    return v;
}
template <class T> void set(std::uint8_t *ram, std::uint32_t at, T v) { std::memcpy(ram + (at & (kRamBytes - 1)), &v, sizeof v); }

struct Field {
    enum Kind { gold, tokens, experience, skill } kind;
    int who = 0, index = 0;
    std::uint32_t at() const {
        const std::uint32_t c = pal::kCharacter + static_cast<std::uint32_t>(who) * pal::kCharacterBytes;
        return kind == gold ? pal::kGold : kind == tokens ? pal::kTokens : kind == experience ? c + pal::kExperience : c + pal::kSkill + 2 * static_cast<std::uint32_t>(index);
    }
    std::uint32_t most() const { return kind == gold ? pal::kMaxGold : kind == tokens ? pal::kMaxTokens : kind == experience ? pal::kMaxExperience : pal::kMaxSkill; }
};

std::optional<Field> field(std::string_view key) {
    if (key == "oro") return Field{Field::gold};
    if (key == "fichas") return Field{Field::tokens};
    const bool exp = key.starts_with("exp."), skill = key.starts_with("habilidad.");
    if (!exp && !skill) return {};
    key.remove_prefix(key.find('.') + 1);
    int index = 0;
    if (skill) {
        if (key.size() < 3 || key[key.size() - 2] != '.' || key.back() < '1' || key.back() >= '1' + pal::kSkills) return {};
        index = key.back() - '1', key.remove_suffix(2);
    }
    const auto it = std::find(kNames.begin(), kNames.end(), key);
    if (it == kNames.end()) return {};
    return Field{exp ? Field::experience : Field::skill, static_cast<int>(it - kNames.begin()), index};
}

bool Cheats::*flag(std::string_view key) {
    if (key == "hp-infinito") return &Cheats::infinite_hp;
    if (key == "mp-infinito") return &Cheats::infinite_mp;
    if (key == "tension-maxima") return &Cheats::max_tension;
    if (key == "un-golpe") return &Cheats::one_hit;
    if (key == "sin-encuentros") return &Cheats::no_encounters;
    return nullptr;
}
int Cheats::*factor(std::string_view key) { return key == "multiplicar-exp" ? &Cheats::experience : key == "multiplicar-oro" ? &Cheats::gold : nullptr; }
bool allowed(int factor) { return factor == 1 || factor == 2 || factor == 3 || factor == 5 || factor == 10; }

bool number(std::string_view v, std::uint32_t &out) {
    const auto r = std::from_chars(v.data(), v.data() + v.size(), out);
    return r.ec == std::errc{} && r.ptr == v.data() + v.size();
}

}

Hooks g_hooks;

void before_add_hp(std::uint8_t *ram, std::uint32_t unit, std::int32_t delta) {
    if (delta >= 0) return;
    const int group = get<std::int16_t>(ram, unit + pal::kUnitGroup);
    const std::int64_t hp = get<std::int32_t>(ram, unit + pal::kUnitHp), most = get<std::int32_t>(ram, unit + pal::kUnitMaxHp), harm = -static_cast<std::int64_t>(delta);
    if (hp <= 0) return;
    // Tras restar el daño queda al máximo.
    if (g_hooks.infinite_hp && group == pal::kPartyGroup) set(ram, unit + pal::kUnitHp, static_cast<std::int32_t>(std::min<std::int64_t>(most + harm, INT32_MAX)));
    // Le quedaba justo lo que quita el golpe: muere como lo decide el juego.
    else if (g_hooks.one_hit && group >= pal::kFirstEnemyGroup) set(ram, unit + pal::kUnitHp, static_cast<std::int32_t>(std::min(hp, harm)));
}

void before_reward(std::uint8_t *ram, std::uint32_t roster) {
    const auto grow = [&](std::uint32_t at, std::uint32_t factor) {
        const std::uint64_t v = get<std::uint32_t>(ram, at);
        // El tope por enemigo impide que la suma de los 99 huecos desborde; el juego aplica luego el suyo al total.
        if (factor > 1) set(ram, at, static_cast<std::uint32_t>(std::max(v, std::min<std::uint64_t>(v * factor, pal::kMaxExperience))));
    };
    for (int i = 0; i < pal::kRosterCount; ++i, roster += pal::kRosterBytes) {
        if (get<std::int16_t>(ram, roster + pal::kRosterId) < 0) continue;
        grow(roster + pal::kRosterExperience, g_hooks.experience), grow(roster + pal::kRosterGold, g_hooks.gold);
    }
}

Order parse_order(std::string_view text) {
    const auto eq = text.find('=');
    if (eq == std::string_view::npos) throw std::runtime_error("se esperaba clave=valor: " + std::string(text));
    Order o{std::string(text.substr(0, eq)), std::string(text.substr(eq + 1))};
    std::uint32_t n = 0;
    if (const auto f = field(o.key)) {
        if (!number(o.value, n) || n > f->most()) throw std::runtime_error(o.key + " admite de 0 a " + std::to_string(f->most()));
        o.is_value = true;
    } else if (flag(o.key)) {
        if (o.value != "si" && o.value != "no") throw std::runtime_error(o.key + " admite si o no");
    } else if (factor(o.key)) {
        if (!number(o.value, n) || n > 10 || !allowed(static_cast<int>(n))) throw std::runtime_error(o.key + " admite 1, 2, 3, 5 o 10");
    } else throw std::runtime_error("WHACK no conoce " + o.key);
    return o;
}

Whack::Whack(std::span<std::uint8_t> ram, bool hooks) : ram_(ram), hooks_(hooks) {
    if (ram.size() < kRamBytes) throw std::runtime_error("WHACK necesita los 32 MB de memoria del EE");
}
Whack::~Whack() { g_hooks = {}; }

std::uint32_t Whack::u32(std::uint32_t at) const { return get<std::uint32_t>(ram_.data(), at); }
std::int32_t Whack::s16(std::uint32_t at) const { return get<std::int16_t>(ram_.data(), at); }
void Whack::put32(std::uint32_t at, std::uint32_t v) { if (u32(at) != v) set(ram_.data(), at, v); }
void Whack::put16(std::uint32_t at, std::int32_t v) { if (s16(at) != v) set(ram_.data(), at, static_cast<std::int16_t>(v)); }

bool Whack::playing() const {
    return launch::dq8_pal::TitleView(ram_).in_game() && (u32(pal::kMembers) & 0xF) && u32(pal::kCharacter + pal::kMaxHp) - 1 < 9999;
}

std::optional<std::int64_t> Whack::value(std::string_view key) const {
    const auto f = field(key);
    if (!f || !playing()) return {};
    return f->kind == Field::skill ? s16(f->at()) : static_cast<std::int64_t>(u32(f->at()));
}

std::vector<std::pair<std::string, std::int64_t>> Whack::values() const {
    std::vector<std::pair<std::string, std::int64_t>> out;
    const auto add = [&](std::string key) { if (const auto v = value(key)) out.emplace_back(std::move(key), *v); };
    add("oro"), add("fichas");
    for (const auto name : kNames) {
        add("exp." + std::string(name));
        for (int i = 1; i <= pal::kSkills; ++i) add("habilidad." + std::string(name) + "." + std::to_string(i));
    }
    return out;
}

std::optional<std::string> Whack::cheats(const Cheats &wanted) {
    if (!allowed(wanted.experience) || !allowed(wanted.gold)) return "los multiplicadores son 1, 2, 3, 5 o 10";
    if (!hooks_ && (wanted.infinite_hp || wanted.one_hit || wanted.experience != 1 || wanted.gold != 1)) return "HP infinito, un golpe y los multiplicadores necesitan el motor nativo";
    cheats_ = wanted;
    g_hooks = {wanted.infinite_hp || wanted.one_hit || wanted.experience != 1 || wanted.gold != 1, wanted.infinite_hp, wanted.one_hit, static_cast<std::uint32_t>(wanted.experience), static_cast<std::uint32_t>(wanted.gold)};
    return {};
}

std::optional<std::string> Whack::apply(const Order &given) {
    Order o;
    try { o = parse_order(given.key + "=" + given.value); }
    catch (const std::exception &e) { return e.what(); }
    if (!o.is_value) {
        Cheats c = cheats_;
        if (const auto f = flag(o.key)) c.*f = o.value == "si";
        else c.*factor(o.key) = std::stoi(o.value);
        return cheats(c);
    }
    if (!playing()) return "no hay ninguna partida en marcha";
    const Field f = *field(o.key);
    const auto v = static_cast<std::uint32_t>(std::stoul(o.value));
    if (f.kind == Field::experience) {
        // El juego sube los niveles que correspondan en la siguiente victoria, pero nunca los baja.
        const int level = std::clamp(s16(f.at() - pal::kExperience + pal::kLevel), 0, pal::kMaxLevel - 1);
        const std::uint32_t least = u32(pal::kLevels + static_cast<std::uint32_t>(f.who) * pal::kLevelsBytes + 4 * static_cast<std::uint32_t>(level));
        if (v < least) return o.key + ": el nivel " + std::to_string(level + 1) + " pide al menos " + std::to_string(least);
    }
    if (f.kind == Field::skill) put16(f.at(), static_cast<std::int32_t>(v));
    else put32(f.at(), v);
    touched_ = true;
    return {};
}

void Whack::tick() {
    if (!cheats_.any() || !playing()) return;
    touched_ = true;
    for (std::uint32_t c = pal::kCharacter; c < pal::kCharacter + pal::kCharacters * pal::kCharacterBytes; c += pal::kCharacterBytes) {
        const auto hp = u32(c + pal::kHp);
        if (cheats_.infinite_hp && hp && hp < u32(c + pal::kMaxHp)) put32(c + pal::kHp, u32(c + pal::kMaxHp));  // a quien ha caído no se le levanta
        if (cheats_.infinite_mp && u32(c + pal::kMp) < u32(c + pal::kMaxMp)) put32(c + pal::kMp, u32(c + pal::kMaxMp));
    }
    for (std::uint32_t i = 0, u = pal::kUnits; i < pal::kUnitCount; ++i, u += pal::kUnitBytes) {
        const auto hp = static_cast<std::int32_t>(u32(u + pal::kUnitHp));
        if (static_cast<std::int32_t>(u32(u + pal::kUnitId)) < pal::kFirstHeroId || s16(u + pal::kUnitGroup) != pal::kPartyGroup || hp <= 0) continue;
        if (cheats_.infinite_hp && hp < static_cast<std::int32_t>(u32(u + pal::kUnitMaxHp))) put32(u + pal::kUnitHp, u32(u + pal::kUnitMaxHp));
        if (cheats_.infinite_mp && s16(u + pal::kUnitMp) < s16(u + pal::kUnitMaxMp)) put16(u + pal::kUnitMp, s16(u + pal::kUnitMaxMp));
        if (cheats_.max_tension) {
            put16(u + pal::kUnitTension, pal::kMaxTension), put16(u + pal::kUnitTensionParts, pal::kMaxTension), put16(u + pal::kUnitTensionParts + 2, pal::kMaxTension);
            put32(u + pal::kUnitStatus, u32(u + pal::kUnitStatus) | pal::kTensionStatus);
        }
    }
    // Los combates de la historia no pasan por este contador.
    if (cheats_.no_encounters && u32(pal::kEncounterZones) && u32(pal::kEncounterRates)) put32(pal::kEncounterLeft, u32(pal::kEncounterStart));
}

std::string report(const Whack &whack, std::string_view id, const std::vector<std::string> &errors, const std::vector<int> &modified_logs) {
    const auto quote = [](std::string_view s) {
        std::string q = "\"";
        for (const char c : s) {
            if (c == '"' || c == '\\') q += '\\';
            q += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
        }
        return q + "\"";
    };
    const auto yes = [](bool v) { return v ? "true" : "false"; };
    const auto &c = whack.cheats();
    std::string s = "{\n  \"version\": 1,\n  \"id\": " + quote(id) + ",\n  \"en_partida\": " + yes(whack.playing()) + ",\n  \"partida_modificada\": " + yes(whack.touched()) + ",\n  \"motor_admite_todo\": " + yes(whack.hooks());
    s += std::string(",\n  \"trucos\": {\"hp-infinito\": ") + yes(c.infinite_hp) + ", \"mp-infinito\": " + yes(c.infinite_mp) + ", \"tension-maxima\": " + yes(c.max_tension) + ", \"un-golpe\": " + yes(c.one_hit) + ", \"sin-encuentros\": " +
         yes(c.no_encounters) + ", \"multiplicar-exp\": " + std::to_string(c.experience) + ", \"multiplicar-oro\": " + std::to_string(c.gold) + "},\n  \"valores\": {";
    const char *comma = "";
    for (const auto &[key, v] : whack.values()) s += comma + quote(key) + ": " + std::to_string(v), comma = ", ";
    s += "},\n  \"diarios_modificados\": [", comma = "";
    for (const int log : modified_logs) s += comma + std::to_string(log), comma = ", ";
    s += "],\n  \"errores\": [", comma = "";
    for (const auto &e : errors) s += comma + quote(e), comma = ", ";
    return s + "]\n}\n";
}

}
