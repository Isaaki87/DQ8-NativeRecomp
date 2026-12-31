// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
//
// DQ8 Native Recomp (2026-12-30): the draw states a game has asked for, as each device keeps them under the shader cache. A state
// says how a batch draws and not how its shader is written, so the list of one API serves the others and outlives a change of the
// shaders; the compiled code does neither. A change of the fields of SpecKey needs new magics.
#pragma once

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

#include "core2_draw_rules.hpp"

namespace coregs::core2 {

struct StateListHeader {
  char magic[8] = {};
  std::uint64_t shaderSet = 0;  // of the shaders the compiled code beside the list was made from
  std::uint32_t keyWords = kSpecFieldCount + 3, count = 0;
};

// False: no list, or not one of this layout.
inline bool read_state_list(const std::filesystem::path &path, const char *magic, std::vector<SpecKey> &keys, std::uint64_t *shaderSet = nullptr) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file) return false;
  const auto size = static_cast<std::uint64_t>(file.tellg());
  StateListHeader header;
  file.seekg(0);
  if (size < sizeof header || !file.read(reinterpret_cast<char *>(&header), sizeof header) || std::memcmp(header.magic, magic, sizeof header.magic) != 0 ||
      header.keyWords != kSpecFieldCount + 3 || size != sizeof header + std::uint64_t{header.count} * sizeof(SpecKey)) return false;
  std::vector<SpecKey> read(header.count);
  if (!file.read(reinterpret_cast<char *>(read.data()), static_cast<std::streamsize>(read.size() * sizeof(SpecKey)))) return false;
  keys.insert(keys.end(), read.begin(), read.end());
  if (shaderSet) *shaderSet = header.shaderSet;
  return true;
}

// Those of the three devices, one list after another: a state may appear more than once.
inline std::vector<SpecKey> states_of_every_api(const std::filesystem::path &cache) {
  std::vector<SpecKey> keys;
  read_state_list(cache / "variants.bin", "GT4VARS1", keys);
  read_state_list(cache / "dx12" / "variants.bin", "IG12VAR1", keys);
  read_state_list(cache / "dx11" / "variants.bin", "IG11VAR1", keys);
  return keys;
}

}  // namespace coregs::core2
