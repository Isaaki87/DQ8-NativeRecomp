// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#pragma once
#ifndef ALCHEMY_VERSION  // solo se cambia al compilar para probar el actualizador
#define ALCHEMY_VERSION "0.0.1"
#endif
namespace alchemy::launcher {
inline constexpr const char *kVersion = ALCHEMY_VERSION;
// La lista, y no releases/latest: GitHub no cuenta ahí las versiones experimentales (pre-release).
inline constexpr const char *kReleases = "https://api.github.com/repos/Isaaki87/DragonQuestVIII-NativeRecomp/releases?per_page=10";
}
