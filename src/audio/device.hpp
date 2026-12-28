// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// La tarjeta de sonido predeterminada, en su propio hilo. Si desaparece o cambia, se abre la nueva; si no hay ninguna, el sonido se
// descarta al ritmo del reloj. El juego no se entera en ningún caso.
#pragma once
#include "audio/echo.hpp"

#include <filesystem>
#include <memory>
#include <string>

namespace alchemy::audio {

struct DeviceStats {
    std::string device;       // vacío: no hay tarjeta
    std::uint64_t opened = 0;  // veces que se ha abierto una
    double buffered_ms = 0;   // lo que la tarjeta aún no ha tocado, de media
    double period_ms = 0, latency_ms = 0;  // de la propia tarjeta
    double clock_ppm = 0;     // su reloj frente al del equipo; solo significa algo tras un minuto
    double cpu_ms = 0;        // tiempo de proceso gastado por este hilo
    std::uint64_t late = 0;   // veces que la tarjeta se encontró vacía
};

class Device {
public:
    // volume: de 0 a 1. record: además, lo que se entrega a la tarjeta, sin el volumen, a un WAV de coma flotante.
    Device(EchoStream &source, float volume, const std::filesystem::path &record = {});
    ~Device();
    DeviceStats stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
