// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Solo en el laboratorio: DepthHLE en paralelo con el motor auténtico. NUNCA contesta al juego: compara con la respuesta de verdad y cuenta
// diferencias (tools/nativo/sombra_profundidad.py).
#pragma once
#include "coregs/coregs.h"
#include "gfx/gs_host.hpp"
#include "hle/depth_hle.hpp"
#include "ps2/gs_observer.hpp"

#include <cstdint>
#include <cstdio>
#include <string>

namespace alchemy::hle {

class DepthShadow final : public ps2::gs::Observer {
public:
    // `real` sigue dibujando y contestando.
    explicit DepthShadow(gfx::GsHost &real, std::string log = {}, bool ignore_holes = false);
    ~DepthShadow() override;
    const coregs::hle::DepthStats &stats() const { return depth_.stats(); }
    std::uint64_t equal = 0, wrong = 0, would_match = 0;  // wrong: se cree capaz y NO coincide, tiene que ser cero

    void gif(int path, const std::uint8_t *data, std::size_t bytes) override;
    void privileged(std::uint32_t address, std::uint64_t value) override;
    void set_crt(std::uint32_t interlace, std::uint32_t mode, std::uint32_t field) override { real_.set_crt(interlace, mode, field); }
    void vblank(bool odd_field) override { real_.vblank(odd_field); }
    bool read_image(std::uint8_t *data, std::uint32_t qwords) override;
    void memory(std::uint8_t *out) override { real_.memory(out); }
    void save(std::vector<std::uint8_t> &out) override { real_.save(out); }
    void load(const std::vector<std::uint8_t> &data) override;

private:
    gfx::GsHost &real_;
    coregs::hle::DepthHle depth_;
    std::FILE *log_ = nullptr;
};

}
