// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launch/dq8_camera.hpp"

#include <algorithm>
#include <cstring>

namespace alchemy::launch::dq8_pal {
namespace {
constexpr std::uint32_t kOptionVertical = 0x40EE04, kOptionHorizontal = 0x40EE05;  // 0: Standard, 1: Inverted
constexpr std::uint32_t kCount = 0x3FEB28, kFirst = 0x3FEB2C, kStride = 0x3C, kMost = 16;  // la lista del gestor de cámaras
constexpr std::uint32_t kClass = 0xC0, kField = 0x3DDBB0, kOther = 0x3DEAF0;              // dentro de una cámara, su clase
constexpr std::uint32_t kTurn = 0x244, kTilt = 0x248, kButtons = 0x24C;                  // palanca a los lados, palanca arriba y abajo, L1 y R1
constexpr std::uint32_t kSign = 0x80000000, kTurnSpeed = 0x3D99999A /* 0,075 */, kTiltSpeed = 0x40400000 /* 3 */;
}

std::uint32_t CameraControl::u32(std::uint32_t at) const {
    std::uint32_t v = 0;
    if (at <= ram_.size() - 4) std::memcpy(&v, ram_.data() + at, 4);
    return v;
}
void CameraControl::put(std::uint32_t at, std::uint32_t value) {
    if (u32(at) != value) std::memcpy(ram_.data() + at, &value, 4);
}

CameraInversion CameraControl::option() const { return {ram_[kOptionHorizontal] == 1, ram_[kOptionVertical] == 1}; }
void CameraControl::option(CameraInversion i) {
    if (option() == i) return;
    ram_[kOptionHorizontal] = i.horizontal, ram_[kOptionVertical] = i.vertical;
}

int CameraControl::orient(CameraInversion i) {
    int found = 0;
    const std::uint32_t n = std::min(u32(kCount), kMost), turn = kTurnSpeed | (i.horizontal ? kSign : 0), tilt = kTiltSpeed | (i.vertical ? kSign : 0);
    for (std::uint32_t k = 0; k < n; ++k) {
        const std::uint32_t p = u32(kFirst + k * kStride);
        if (p < 0x480000 || p % 16 || p > ram_.size() - 0x260) continue;
        if (const auto c = u32(p + kClass); c != kField && c != kOther) continue;
        if ((u32(p + kTurn) & ~kSign) != kTurnSpeed || (u32(p + kButtons) & ~kSign) != kTurnSpeed || (u32(p + kTilt) & ~kSign) != kTiltSpeed) continue;
        put(p + kTurn, turn), put(p + kButtons, turn), put(p + kTilt, tilt);
        ++found;
    }
    return found;
}

int CameraChoice::tick(CameraControl &camera, int wanted) {
    const auto pack = [](CameraInversion i) { return (i.horizontal ? kHorizontal : 0) | (i.vertical ? kVertical : 0); };
    const int now = pack(camera.option());
    if (wanted == kUnset ? now != 0 : seen_ != kUnset && wanted == asked_ && now != seen_) wanted = now;
    const int use = std::max(wanted, 0);
    const CameraInversion i{(use & kHorizontal) != 0, (use & kVertical) != 0};
    camera.option(i), camera.orient(i);
    seen_ = use, asked_ = wanted;
    return wanted;
}

}
