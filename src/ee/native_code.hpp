// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Código del EE y del VU1 traducido del disco del usuario. Se genera en su equipo y nunca se distribuye. Llega de dos formas: como biblioteca,
// la que prepara Alchemy Builder (ee/module.hpp), o dentro del ejecutable en una compilación de desarrollo con generated/. Sin él, intérprete.
#pragma once
#include "launch/config.hpp"

#include <filesystem>
#include <string>

namespace alchemy::ee {

// Carga la biblioteca de Alchemy Builder. Devuelve por qué no vale, o nada. No hace nada si el código ya va dentro del ejecutable.
std::string load_module(const std::filesystem::path &file);
// Las cabeceras, los traductores y las recetas de este programa: una biblioteca hecha con otras no vale.
const char *module_id();

bool available();
// Huella del código generado: forma parte de la identidad de los estados.
const char *fingerprint();
// Registra la variante pedida, o la mejor que admita esta CPU, y devuelve su nombre. Lanza si no se puede usar.
std::string register_native(launch::Simd wanted);

// Programas VU1 traducidos. El runtime los reconoce por huella y contenido; los demás van al intérprete.
bool vu1_available();
const char *vu1_fingerprint();
// La misma variante que register_native.
void register_vu1(launch::Simd wanted);

}
