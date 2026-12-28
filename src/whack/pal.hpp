// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Direcciones del ejecutable PAL SLES_539.74 que usa WHACK. Solo valen para el SHA-256 de launch/dq8_pal.hpp, que la sesión exige antes
// de arrancar. Salen de observar el juego en marcha y de leer su propio código: docs/WHACK.md.
#pragma once
#include <cstdint>

namespace alchemy::whack::pal {

// Partida en memoria
inline constexpr std::uint32_t kGold = 0x409B40, kMembers = 0x409B44, kTokens = 0x40ED50;
inline constexpr std::uint32_t kMaxGold = 99'999'999, kMaxTokens = 99'999'999, kMaxExperience = 0xFFFFFF;  // los topes que aplica el juego
inline constexpr std::uint32_t kCharacter = 0x409B70, kCharacterBytes = 0x68;
inline constexpr int kCharacters = 4, kSkills = 5, kMaxSkill = 100, kMaxLevel = 99;
inline constexpr std::uint32_t kMaxHp = 0, kHp = 4, kMaxMp = 8, kMp = 0xC, kLevel = 0x10, kExperience = 0x18, kSkill = 0x3A;  // dentro de un personaje
inline constexpr std::uint32_t kLevels = 0x41E5E0, kLevelsBytes = 400;  // experiencia total que pide cada nivel, por personaje

// Combate
inline constexpr std::uint32_t kUnits = 0x421AD0, kUnitBytes = 0x590;
inline constexpr int kUnitCount = 32, kFirstHeroId = 1000;
inline constexpr std::uint32_t kUnitId = 0, kUnitGroup = 0x10, kUnitMaxHp = 0x64, kUnitHp = 0x68, kUnitMaxMp = 0x6C, kUnitMp = 0x6E, kUnitTension = 0xA6, kUnitTensionParts = 0xAA, kUnitStatus = 0x158;  // dentro de un combatiente
inline constexpr int kPartyGroup = 0, kFirstEnemyGroup = 2, kMaxTension = 4;
inline constexpr std::uint32_t kTensionStatus = 0x1000;
inline constexpr std::uint32_t kRosterBytes = 0x24, kRosterId = 4, kRosterExperience = 0x18, kRosterGold = 0x1C;  // enemigos del combate, para la recompensa
inline constexpr int kRosterCount = 99;

// Contador de encuentros: baja al andar por zonas con monstruos y al llegar a cero hay combate
inline constexpr std::uint32_t kEncounterZones = 0x421414, kEncounterRates = 0x421420, kEncounterLeft = 0x421434, kEncounterStart = 0x421438;

// Funciones originales que se envuelven al compilar el código traducido: sumar HP a un combatiente y calcular la recompensa de la victoria.
inline constexpr std::uint32_t kAddHpUnit = 0x35C000, kAddHp = 0x35DB60, kRewardUnit = 0x358000, kReward = 0x3583B0;

}
