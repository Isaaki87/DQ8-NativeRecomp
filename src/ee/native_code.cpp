// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "ee/native_code.hpp"
#include "ee/module.hpp"
#include "ps2/generated.hpp"
#include "ps2/system.hpp"
#include "ps2/vu_ops.hpp"
#include "simd/cpu_features.hpp"
#include "whack/hooks.hpp"

#include <cmath>
#include <cstring>
#include <stdexcept>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

#ifdef ALCHEMY_EE_ID
void register_generated_code_sse2();
void register_generated_code_sse41();
void register_generated_code_avx2();
#endif

#ifdef ALCHEMY_VU1_ID
void register_generated_vu_sse2();
void register_generated_vu_sse41();
void register_generated_vu_avx2();
void register_generated_vu_aparte_sse2();
void register_generated_vu_aparte_sse41();
void register_generated_vu_aparte_avx2();
#endif

namespace alchemy::ee {

const char *module_id() { return ALCHEMY_MODULO_ID; }

#if defined(ALCHEMY_EE_ID) || defined(ALCHEMY_VU1_ID)
namespace {
launch::Simd choose(launch::Simd wanted) {
    using launch::Simd;
    const auto cpu = simd::detect();
    const bool sse41 = cpu.usable(simd::Isa::Sse41), avx2 = cpu.usable(simd::Isa::Avx2);
    if (wanted == Simd::automatic) wanted = avx2 ? Simd::avx2 : sse41 ? Simd::sse41 : Simd::sse2;
    if ((wanted == Simd::avx2 && !avx2) || (wanted == Simd::sse41 && !sse41)) throw std::runtime_error("esta CPU no admite la variante SIMD pedida");
    return wanted;
}
}
#endif

#ifdef ALCHEMY_EE_ID
bool available() { return true; }
const char *fingerprint() { return ALCHEMY_EE_ID; }

std::string register_native(launch::Simd wanted) {
    using launch::Simd;
    switch (choose(wanted)) {
    case Simd::avx2: register_generated_code_avx2(); return "avx2";
    case Simd::sse41: register_generated_code_sse41(); return "sse41";
    default: register_generated_code_sse2(); return "sse2";
    }
}
std::string load_module(const std::filesystem::path &) { return {}; }
#elif defined(_WIN32)
namespace {
const Module *g_module = nullptr;
double square_root(double v) { return std::sqrt(v); }
float arc_tangent(float v) { return std::atan(v); }
float arc_tangent2(float y, float x) { return std::atan2(y, x); }
float sine(float v) { return std::sin(v); }
float exponential(float v) { return std::exp(v); }

const char *name_of(launch::Simd v) { return v == launch::Simd::avx2 ? "avx2" : v == launch::Simd::sse41 ? "sse41" : "sse2"; }
}

std::string load_module(const std::filesystem::path &file) {
    if (g_module) return {};
    static const void *const links[] = {
#define DATO(object, name) &object,
#define FUNCION(function, name) reinterpret_cast<const void *>(&function),
#include "ee/enlaces.inc"
#undef FUNCION
#undef DATO
    };
    const HMODULE dll = LoadLibraryExW(std::filesystem::absolute(file).c_str(), nullptr, 0);
    if (!dll) return "la aventura no esta preparada en este equipo";
    const auto *m = reinterpret_cast<const Module *>(reinterpret_cast<const void *>(GetProcAddress(dll, "alchemy_modulo")));
    std::string why;
    if (!m || m->format != kModuleFormat || std::string(m->id) != ALCHEMY_MODULO_ID || m->link_count != std::size(links)) why = "la aventura se preparo con otra version del programa";
    else if (const std::string isa = m->isa; isa != "sse2" && !simd::detect().usable(isa == "avx2" ? simd::Isa::Avx2 : simd::Isa::Sse41)) why = "la aventura se preparo para otro procesador";
    if (!why.empty()) return FreeLibrary(dll), why;
    std::copy(std::begin(links), std::end(links), m->links);
    g_module = m;
    return {};
}
bool available() { return g_module; }
const char *fingerprint() { return g_module ? g_module->ee : ""; }
std::string register_native(launch::Simd wanted) {
    if (!g_module) throw std::runtime_error("la aventura no esta preparada: use «Recompilar juego»");
    if (wanted != launch::Simd::automatic && std::string(g_module->isa) != name_of(wanted)) throw std::runtime_error("la aventura esta preparada para otra variante SIMD");
    g_module->register_ee();
    return g_module->isa;
}
#else
std::string load_module(const std::filesystem::path &) { return "sin biblioteca en este sistema"; }
bool available() { return false; }
const char *fingerprint() { return ""; }
std::string register_native(launch::Simd) { throw std::runtime_error("esta compilacion no lleva codigo nativo: genere el suyo con tools/nativo/generar.py"); }
#endif

#ifdef ALCHEMY_VU1_ID
bool vu1_available() { return true; }
const char *vu1_fingerprint() { return ALCHEMY_VU1_ID; }
void register_vu1(launch::Simd wanted) {
    switch (choose(wanted)) {
    case launch::Simd::avx2: register_generated_vu_avx2(), register_generated_vu_aparte_avx2(); break;
    case launch::Simd::sse41: register_generated_vu_sse41(), register_generated_vu_aparte_sse41(); break;
    default: register_generated_vu_sse2(), register_generated_vu_aparte_sse2(); break;
    }
    // Sin esto, un enlace que se quede con otra definición vacía interpretaría en silencio.
    if (!ps2::vu::registered_programs()) throw std::runtime_error("no se ha registrado ningun programa VU1 traducido");
}
#elif !defined(ALCHEMY_EE_ID) && defined(_WIN32)
bool vu1_available() { return g_module; }
const char *vu1_fingerprint() { return g_module ? g_module->vu1 : ""; }
void register_vu1(launch::Simd) {  // la biblioteca lleva una sola variante, que register_native ya ha comprobado
    if (!g_module) throw std::runtime_error("la aventura no esta preparada: use «Recompilar juego»");
    g_module->register_vu1();
    if (!ps2::vu::registered_programs()) throw std::runtime_error("no se ha registrado ningun programa VU1 traducido");
}
#else
bool vu1_available() { return false; }
const char *vu1_fingerprint() { return ""; }
void register_vu1(launch::Simd) { throw std::runtime_error("esta compilacion no lleva programas VU1 traducidos"); }
#endif

}
