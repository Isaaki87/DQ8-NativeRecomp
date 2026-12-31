// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// P tarda en llegar: hasta entonces MFP lee el resultado anterior. Sin esto, las hojas de DQ8 tomaban la curvatura de la hoja siguiente y la última
// de cada tanda, la de un dato que no era suyo: saltaba por la pantalla.
#include "vu1_000.cpp"
#include "vu1_table.cpp"  // lo que ha escrito vurecomp a partir de vu1_efu_programa.cpp

#include <cmath>
#include <cstdio>
#include <cstring>

int main(int argc, char **) {
    const bool negative = argc > 1;
    alignas(16) static std::uint8_t mem[16384];
    const float in[4] = {0.25f, 0.5f, 0.75f, 1.0f};
    std::memcpy(mem, in, 16);
    ps2::Vu0Regs r{};
    r.vf[0].w[3] = 0x3F800000u;
    gen::kVuPrograms[0].function(r, mem);
    float out[4];
    std::memcpy(out, mem + 16, 16);
    const float want[4] = {std::sin(in[negative ? 1 : 0]), std::sin(in[0]), std::sin(in[1]), std::sin(in[2])};
    const char *what[4] = {"justo despues de lanzar otro", "un ciclo antes de llegar", "al llegar", "lanzar otro espera al que esta en marcha"};
    int bad = 0;
    for (int i = 0; i < 4; ++i)
        if (out[i] != want[i]) std::printf("FALLA %s: %g en vez de %g\n", what[i], static_cast<double>(out[i]), static_cast<double>(want[i])), ++bad;
    if (!bad) std::puts("retardo de P: correcto");
    return negative ? bad != 1 : bad != 0;
}
