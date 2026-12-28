// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Compresor y descompresor propios del formato público de bloque LZ4. Sin dependencias.
#pragma once
#include <cstdint>
#include <span>
#include <vector>

namespace alchemy::save {

std::vector<std::uint8_t> lz4_compress(std::span<const std::uint8_t> in);
// Rellena `out` exactamente. Falso si los datos no son válidos; nunca lee ni escribe fuera.
bool lz4_decompress(std::span<const std::uint8_t> in, std::span<std::uint8_t> out);

}
