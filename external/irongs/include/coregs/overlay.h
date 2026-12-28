// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
//
// Sprites cut from a sheet the host recognises (a font), shown with the host's own coverage at output resolution. The renderer
// keeps those sprites aside instead of drawing them, carries them along when their buffer is copied to the one that is shown, and
// lays them over the presented picture. Whatever is drawn over them afterwards, or reads them, gets the game's own sprites first,
// in the game's order. Without an overlay nothing here runs.
#pragma once

#include <cstdint>

namespace coregs {

class SpriteOverlay {
public:
  struct Cover {
    const std::uint8_t *bytes = nullptr;  // width x height, 0..255; stays valid and unchanged for good
    int x = 0, y = 0, width = 0, height = 0;  // where it goes from the corner of the cell, in output pixels
  };
  virtual ~SpriteOverlay() = default;
  // A 512 x 256 texture of 4-bit texels (one per byte) and its palette (RGBA8, alpha 0..128): a sheet number, or -1.
  // Asked once per content.
  virtual int sheet(const std::uint8_t *texels, const std::uint32_t palette[16]) = 0;
  // The cell that shows the texels u0,v0..u1,v1, its rectangle in texels and, inside it, the one with something drawn (empty when
  // there is nothing); -1 leaves the sprite to the game.
  virtual int cell(int sheet, float u0, float v0, float u1, float v1, float rect[4], float ink[4]) = 0;
  // The cell drawn width x height output pixels large.
  virtual Cover cover(int sheet, int cell, int width, int height, bool under) = 0;
};

}  // namespace coregs
