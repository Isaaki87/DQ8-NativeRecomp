// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Reloj monótono y espera con precisión de décimas de milisegundo.
#pragma once
#include <cstdint>

namespace alchemy::util {
std::uint64_t now_ns();
void sleep_until_ns(std::uint64_t when);
void favour_this_thread();  // un punto por encima de lo normal: si faltan núcleos, espera otro
void defer_this_thread();   // un punto por debajo
}
