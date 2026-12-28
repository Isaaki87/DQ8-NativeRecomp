// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// WHACK sobre una memoria inventada, sin datos del juego: límites, activación, desactivación, funciones envueltas y marcas.
// Con --inyectar, una partida que debería seguir intacta aparece cambiada y la prueba tiene que fallar.
#include "whack/hooks.hpp"
#include "whack/ledger.hpp"
#include "whack/pal.hpp"
#include "whack/whack.hpp"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace alchemy::whack;

static int failures = 0;
static void check(bool ok, const char *what) {
    if (!ok) ++failures;
    std::printf("%s %s\n", ok ? "bien " : "FALLO", what);
}

int main(int argc, char **argv) {
    const bool inject = argc > 2 && std::string(argv[2]) == "--inyectar";
    std::vector<std::uint8_t> ram(32u << 20);
    const auto put = [&](std::uint32_t at, auto v) { std::memcpy(ram.data() + at, &v, sizeof v); };
    const auto u32 = [&](std::uint32_t at) { std::uint32_t v; std::memcpy(&v, ram.data() + at, 4); return v; };
    const auto s16 = [&](std::uint32_t at) { std::int16_t v; std::memcpy(&v, ram.data() + at, 2); return v; };
    const auto fails = [](const char *text) { try { (void)parse_order(text); return false; } catch (const std::exception &) { return true; } };

    for (const char *bad : {"", "oro", "oro=", "oro=-1", "oro=100000000", "fichas=99999999999", "exp.heroe=16777216", "exp.otro=1", "habilidad.heroe.0=1", "habilidad.heroe.6=1", "habilidad.heroe.1=101", "habilidad=1", "habilidad.1=1",
                            "hp-infinito=1", "multiplicar-exp=4", "multiplicar-oro=0", "nada=1", "oro=5 "}) check(fails(bad), bad);
    for (const char *good : {"oro=99999999", "fichas=0", "exp.angelo=16777215", "habilidad.jessica.5=100", "hp-infinito=no", "multiplicar-exp=10"}) check(!fails(good), good);

    {
        Whack w(ram, true);
        check(!w.playing() && !w.value("oro") && w.apply(parse_order("oro=5")), "sin partida no se escribe");
        put(pal::kMembers, 3u), put(pal::kCharacter + pal::kMaxHp, 22u);
        check(!w.playing(), "la partida de fábrica del arranque no cuenta");
        put(0x45EC80, 0x336F574Du), put(0x45EC84, 6u);
        check(!w.playing(), "ni la del título");
        put(0x45EC84, 5u);
        // Una partida: héroe de nivel 3 con 20/30 HP, y Yangus caído.
        put(pal::kMembers, 3u), put(pal::kGold, 50u);
        const std::uint32_t hero = pal::kCharacter, yangus = hero + pal::kCharacterBytes;
        put(hero + pal::kMaxHp, 30u), put(hero + pal::kHp, 20u), put(hero + pal::kMaxMp, 9u), put(hero + pal::kMp, 1u), put(hero + pal::kLevel, std::int16_t{2}), put(hero + pal::kExperience, 60u);
        put(yangus + pal::kMaxHp, 40u), put(pal::kLevels + 8, 45u);
        // Un combate: héroe, Yangus y un enemigo.
        const std::uint32_t uh = pal::kUnits, uy = uh + pal::kUnitBytes, ue = uy + pal::kUnitBytes, roster = 0x500000;
        for (int i = 0; i < pal::kUnitCount; ++i) put(uh + static_cast<std::uint32_t>(i) * pal::kUnitBytes, -1);
        put(uh, 1000), put(uh + pal::kUnitMaxHp, 30u), put(uh + pal::kUnitHp, 20u), put(uh + pal::kUnitMaxMp, std::int16_t{9});
        put(uy, 1001), put(uy + pal::kUnitMaxHp, 40u);
        put(ue, 2), put(ue + pal::kUnitGroup, std::int16_t{2}), put(ue + pal::kUnitMaxHp, 500u), put(ue + pal::kUnitHp, 500u);
        for (int i = 0; i < pal::kRosterCount; ++i) put(roster + static_cast<std::uint32_t>(i) * pal::kRosterBytes + pal::kRosterId, std::int16_t{-1});
        put(roster + pal::kRosterId, std::int16_t{2}), put(roster + pal::kRosterExperience, 7u), put(roster + pal::kRosterGold, 4u), put(roster + pal::kRosterBytes + pal::kRosterGold, 9u);
        put(pal::kEncounterZones, 1u), put(pal::kEncounterRates, 1u), put(pal::kEncounterStart, 117.5f), put(pal::kEncounterLeft, 3.0f);

        const auto before = ram;
        w.tick();
        if (inject) ram[pal::kGold] ^= 1;
        check(w.playing() && ram == before && !w.touched() && !g_hooks.armed, "apagado no cambia ni un byte");

        check(!w.apply(parse_order("oro=99999999")) && u32(pal::kGold) == 99999999 && w.value("oro") == 99999999, "oro exacto");
        check(!w.apply(parse_order("fichas=1234")) && u32(pal::kTokens) == 1234, "fichas exactas");
        check(!w.apply(parse_order("habilidad.yangus.5=77")) && s16(yangus + pal::kSkill + 8) == 77, "habilidad");
        check(w.apply(parse_order("exp.heroe=44")) && u32(hero + pal::kExperience) == 60, "experiencia por debajo del nivel, rechazada");
        check(!w.apply(parse_order("exp.heroe=45")) && u32(hero + pal::kExperience) == 45, "experiencia exacta");
        check(w.touched() && w.values().size() == 2 + 4 * 6, "partida señalada y consulta completa");

        check(!w.cheats({true, true, true, true, true, 10, 3}) && g_hooks.armed, "todo activado");
        w.tick();
        check(u32(hero + pal::kHp) == 30 && u32(hero + pal::kMp) == 9 && u32(yangus + pal::kHp) == 0, "HP y MP fuera de combate; el caído sigue caído");
        check(u32(uh + pal::kUnitHp) == 30 && s16(uh + pal::kUnitMp) == 9 && s16(uh + pal::kUnitTension) == 4 && (u32(uh + pal::kUnitStatus) & 0x1000), "HP, MP y tensión en combate");
        check(s16(uy + pal::kUnitTension) == 0 && s16(ue + pal::kUnitTension) == 0 && u32(ue + pal::kUnitHp) == 500, "ni caídos ni enemigos");
        check(u32(pal::kEncounterLeft) == u32(pal::kEncounterStart), "contador de encuentros lleno");
        before_add_hp(ram.data(), uh, -900);
        check(u32(uh + pal::kUnitHp) == 930, "un golpe mortal deja el máximo");
        before_add_hp(ram.data(), ue, 5);
        check(u32(ue + pal::kUnitHp) == 500, "curar a un enemigo no lo mata");
        before_add_hp(ram.data(), ue, -1);
        check(u32(ue + pal::kUnitHp) == 1, "al enemigo le queda justo el golpe");
        before_reward(ram.data(), roster);
        check(u32(roster + pal::kRosterExperience) == 70 && u32(roster + pal::kRosterGold) == 12 && u32(roster + pal::kRosterBytes + pal::kRosterGold) == 9, "multiplicadores");
        put(roster + pal::kRosterExperience, 0xFFFFFFF0u), put(roster + pal::kRosterGold, 9'000'000u), before_reward(ram.data(), roster);
        check(u32(roster + pal::kRosterExperience) == 0xFFFFFFF0u && u32(roster + pal::kRosterGold) == pal::kMaxExperience, "sin desbordar");

        check(!w.cheats(Cheats{}) && !g_hooks.armed, "todo desactivado");
        const auto off = ram;
        put(uh + pal::kUnitHp, 2u), put(pal::kEncounterLeft, 1.0f);
        w.tick();
        check(u32(uh + pal::kUnitHp) == 2 && u32(pal::kEncounterLeft) != u32(pal::kEncounterStart), "desactivado no actúa");
        check(w.cheats({.experience = 4}).has_value() && !w.cheats().any(), "multiplicador no admitido");
        check(report(w, "a\"b", {"x"}, {3}).find("\"diarios_modificados\": [3]") != std::string::npos, "informe");
    }
    {
        Whack w(ram, false);
        check(w.cheats({.infinite_hp = true}) && w.cheats({.gold = 2}) && !w.cheats({.infinite_mp = true, .no_encounters = true}), "sin motor nativo se avisa");
    }

    const std::filesystem::path dir = argc > 1 ? argv[1] : "whack";
    std::filesystem::remove_all(dir);
    {
        Ledger l(dir);
        check(l.empty() && !std::filesystem::exists(dir), "sin marcas no se crea nada");
        l.saving({{1, "aa"}}, {{1, "aa"}, {2, "bb"}}, true), l.state("9-9");
        l.saving({{1, "aa"}, {2, "bb"}}, {{1, "cc"}, {2, "bb"}}, false);
    }
    Ledger l(dir);
    check(l.marked({{1, "cc"}, {2, "bb"}}) == std::vector<int>{2} && l.state_marked("9-9") && !l.state_marked("9-8"), "marcas tras reabrir");
    l.saving({{2, "bb"}}, {{2, "dd"}}, false);
    check(l.marked({{2, "dd"}}).empty() && l.log_marked("bb"), "regrabado limpio sin marca; la copia antigua la conserva");
    std::filesystem::remove_all(dir);
    std::printf("%d fallos\n", failures);
    return failures ? 1 : 0;
}
