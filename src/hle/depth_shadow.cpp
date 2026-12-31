// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "hle/depth_shadow.hpp"
#include "hw_gs_registers.hpp"
#include "trace/gs_trace.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace alchemy::hle {

DepthShadow::DepthShadow(gfx::GsHost &real, std::string log, bool ignore_holes) : real_(real), depth_(ignore_holes) {
    if (!log.empty()) log_ = std::fopen(log.c_str(), "w"), depth_.log(log_);
}
DepthShadow::~DepthShadow() { if (log_) std::fclose(log_); }

void DepthShadow::gif(int path, const std::uint8_t *data, std::size_t bytes) { real_.gif(path, data, bytes), depth_.gif(path, data, bytes); }

void DepthShadow::privileged(std::uint32_t address, std::uint64_t value) {
    real_.privileged(address, value);
    if ((address & ~7u) == 0x12001000u && (value & 0x200u)) depth_.reset();
}

bool DepthShadow::read_image(std::uint8_t *data, std::uint32_t qwords) {
    const bool ok = real_.read_image(data, qwords);
    std::vector<std::uint8_t> mine(std::size_t{qwords} * 16);
    const unsigned doubt = depth_.answer(mine.data(), mine.size());
    const bool equal = !std::memcmp(mine.data(), data, mine.size());
    if (doubt) would_match += equal;
    else ++(equal ? this->equal : wrong);
    if (log_) std::fprintf(log_, "%llu dudas=%u iguales=%d\n", static_cast<unsigned long long>(ps2::gs::observed_frame()), doubt, equal);
    return ok;
}

void DepthShadow::load(const std::vector<std::uint8_t> &data) {
    real_.load(data);
    const auto bytes = real_.renderer()->save_registers();
    coregs::RegisterFile registers;
    if (bytes.size() != sizeof registers) throw std::runtime_error("el estado del GS esta a mitad de un paquete");
    std::memcpy(&registers, bytes.data(), sizeof registers);
    depth_.begin(registers);
}

}
