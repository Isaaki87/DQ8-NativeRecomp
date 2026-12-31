// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Segunda instancia del VIF1, el VU1 y PATH3 del runtime, con su propio estado, para ejecutar una lista del juego sin que se entere la primera.
// Es el mismo código fuente compilado otra vez con el espacio de nombres `ps2` cambiado: el runtime no se toca, porque su huella es la
// identidad de los estados guardados. Solo hay una y la usa un único hilo.
#pragma once

#include <cstddef>
#include <cstdint>

namespace alchemy::hle::aparte {

using Sink = void (*)(void *who, int path, const std::uint8_t *data, std::size_t bytes);
void connect(Sink sink, void *who);  // lo que saldría hacia el GS
// Lo que escriben ps2::vif::state y ps2::vu::state, seguidos, y si PATH3 está cerrada.
void sync(const std::uint8_t *state, std::size_t bytes, std::uint32_t version, bool path3_masked);
void vif1(const std::uint8_t *data, std::uint32_t qwc, std::uint32_t skip);
void vif1_write(std::uint32_t reg, std::uint32_t value);
void gif(int path, const std::uint8_t *data, std::uint32_t qwc);
void path3_idle();
void vu_reset();
std::size_t programs();  // traducidos registrados; sin ellos iría por el intérprete, demasiado lento

}
