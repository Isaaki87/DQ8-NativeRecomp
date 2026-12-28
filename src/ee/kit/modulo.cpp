// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Lo compila Alchemy Builder junto al código traducido. Cada enlace es una ranura que rellena el programa al cargar la biblioteca; así no
// hace falta ninguna biblioteca de importación ni que el ejecutable conserve su nombre.
#include "ee/module.hpp"

asm(".data\n.balign 8\n.globl alchemy_ranuras\nalchemy_ranuras:\n");
#define DATO(object, name) asm(".globl \"__imp_" name "\"\n\"__imp_" name "\": .quad 0\n");
#define FUNCION(function, name) DATO(function, name)
#include "ee/enlaces.inc"
#undef FUNCION
#undef DATO
asm(".globl alchemy_ranuras_fin\nalchemy_ranuras_fin:\n.text\n");
#define DATO(object, name)
#define FUNCION(function, name) asm(".globl \"" name "\"\n\"" name "\": jmpq *\"__imp_" name "\"(%rip)\n");
#include "ee/enlaces.inc"

extern "C" {
int _fltused = 0;
extern const void *alchemy_ranuras[];
}
void register_generated_code();
void register_generated_vu();

#undef FUNCION
#undef DATO
#define DATO(object, name) +1
#define FUNCION(function, name) +1
extern "C" __declspec(dllexport) const alchemy::ee::Module alchemy_modulo = {alchemy::ee::kModuleFormat, ALCHEMY_MODULO_ID, ALCHEMY_EE_ID, ALCHEMY_VU1_ID, ALCHEMY_ISA, register_generated_code, register_generated_vu, alchemy_ranuras, 0
#include "ee/enlaces.inc"
};
