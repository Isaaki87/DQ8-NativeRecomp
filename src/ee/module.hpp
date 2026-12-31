// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// La aventura compilada en el equipo del usuario (aventura.dll) y el programa, que se entrega hecho y no lleva nada del juego.
// Alchemy Builder la compila con su propio Clang (src/ee/kit): sin bibliotecas de Windows ni de C++, solo con lo que hay en enlaces.inc.
#pragma once
#include <cstdint>

namespace alchemy::ee {

struct Module {
    std::uint32_t format;      // kModuleFormat
    const char *id;            // cabeceras, traductores y recetas con los que se hizo: ALCHEMY_MODULO_ID
    const char *ee, *vu1;      // huellas del código traducido, las mismas que en una compilación entera
    const char *isa;
    void (*register_ee)();
    void (*register_vu1)();
    const void **links;        // los rellena el programa, en el orden de enlaces.inc
    std::uint32_t link_count;
};
inline constexpr std::uint32_t kModuleFormat = 2;  // 2: el VU1 también va en la variante del procesador

}
