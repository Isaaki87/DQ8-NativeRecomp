// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
//
// DQ8 Native Recomp (2026-12-30): the DXIL of the known draw states, compiled when the product is built. DXIL is the same for every
// GPU: the driver turns it into its own code when a pipeline is created. A key names a shader as VariantStore::code does (its HLSL,
// the DXC flags and its constants) and several keys may share one code, so what two scales have in common is stored once. The pack
// carries the hash of the engine's shaders: another engine ignores all of it and compiles. Compressed with the LZMS of Windows.
#pragma once

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <compressapi.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace coregs::core2 {

class DxilPack {
public:
  static std::uint64_t hash(const void *data, std::size_t size) {
    std::uint64_t h = 1469598103934665603ull;
    for (std::size_t i = 0; i < size; ++i) h = (h ^ static_cast<const std::uint8_t *>(data)[i]) * 1099511628211ull;
    return h;
  }

  // False with `why`: no pack, a damaged one, or the pack of an engine with other shaders. The caller then compiles.
  bool open(const std::filesystem::path &path, std::uint64_t set, std::string &why) {
    index_ = {}, blobs_ = {}, raw_ = {};
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return why = "no pack", false;
    const auto size = static_cast<std::uint64_t>(file.tellg());
    Header h;
    file.seekg(0);
    if (size < sizeof h || !file.read(reinterpret_cast<char *>(&h), sizeof h) || std::memcmp(h.magic, kMagic, sizeof h.magic) != 0 ||
        size != sizeof h + h.stored || h.raw > kMaxRaw) return why = "not a pack of this layout", false;
    if (h.set != set) return why = "made for other shaders", false;
    std::vector<std::uint8_t> stored(static_cast<std::size_t>(h.stored)), raw(static_cast<std::size_t>(h.raw));
    if (!file.read(reinterpret_cast<char *>(stored.data()), static_cast<std::streamsize>(stored.size()))) return why = "it cannot be read", false;
    if (!squeeze(false, stored, raw) || raw.size() != h.raw || hash(raw.data(), raw.size()) != h.content) return why = "damaged", false;
    const std::uint64_t tables = std::uint64_t{h.keys} * sizeof(Entry) + std::uint64_t{h.blobs} * sizeof(Span);
    if (tables > raw.size()) return why = "damaged", false;
    std::vector<Entry> index(h.keys);
    std::vector<Span> blobs(h.blobs);
    std::memcpy(index.data(), raw.data(), index.size() * sizeof(Entry));
    std::memcpy(blobs.data(), raw.data() + index.size() * sizeof(Entry), blobs.size() * sizeof(Span));
    for (const Span &b : blobs) if (b.offset < tables || b.offset > raw.size() || b.size > raw.size() - b.offset) return why = "damaged", false;
    for (const Entry &e : index) if (e.blob >= blobs.size()) return why = "damaged", false;
    index_ = std::move(index), blobs_ = std::move(blobs), raw_ = std::move(raw);
    return true;
  }
  bool empty() const { return index_.empty(); }
  std::size_t keys() const { return index_.size(); }
  std::size_t blobs() const { return blobs_.size(); }

  bool find(std::uint64_t key, std::vector<std::uint8_t> &out) const {  // any thread
    const auto at = std::lower_bound(index_.begin(), index_.end(), key, [](const Entry &e, std::uint64_t k) { return e.key < k; });
    if (at == index_.end() || at->key != key) return false;
    const Span &b = blobs_[at->blob];
    out.assign(raw_.begin() + static_cast<std::ptrdiff_t>(b.offset), raw_.begin() + static_cast<std::ptrdiff_t>(b.offset + b.size));
    return true;
  }

  // The same codes always give the same file.
  static bool write(const std::filesystem::path &path, std::uint64_t set, const std::map<std::uint64_t, std::vector<std::uint8_t>> &codes, std::size_t &distinct, std::uint64_t &rawSize) {
    std::map<std::string_view, std::uint32_t> once;
    std::vector<Entry> index;
    std::vector<Span> blobs;
    std::vector<std::string_view> order;
    for (const auto &[key, code] : codes) {
      const std::string_view text(reinterpret_cast<const char *>(code.data()), code.size());
      const auto [at, fresh] = once.emplace(text, static_cast<std::uint32_t>(order.size()));
      if (fresh) order.push_back(text);
      index.push_back({key, at->second, 0});
    }
    std::uint64_t offset = index.size() * sizeof(Entry) + order.size() * sizeof(Span);
    for (const std::string_view text : order) blobs.push_back({offset, text.size()}), offset += text.size();
    std::vector<std::uint8_t> raw(static_cast<std::size_t>(offset)), stored;
    std::memcpy(raw.data(), index.data(), index.size() * sizeof(Entry));
    std::memcpy(raw.data() + index.size() * sizeof(Entry), blobs.data(), blobs.size() * sizeof(Span));
    for (std::size_t i = 0; i < order.size(); ++i) std::memcpy(raw.data() + blobs[i].offset, order[i].data(), order[i].size());
    if (!squeeze(true, raw, stored)) return false;
    Header h;
    std::memcpy(h.magic, kMagic, sizeof h.magic);
    h.set = set, h.keys = static_cast<std::uint32_t>(index.size()), h.blobs = static_cast<std::uint32_t>(order.size());
    h.raw = raw.size(), h.stored = stored.size(), h.content = hash(raw.data(), raw.size());
    distinct = order.size(), rawSize = raw.size();
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char *>(&h), sizeof h);
    file.write(reinterpret_cast<const char *>(stored.data()), static_cast<std::streamsize>(stored.size()));
    return static_cast<bool>(file.flush());
  }

private:
  struct Header { char magic[8] = {}; std::uint64_t set = 0; std::uint32_t keys = 0, blobs = 0; std::uint64_t raw = 0, stored = 0, content = 0; };
  struct Entry { std::uint64_t key; std::uint32_t blob, zero; };
  struct Span { std::uint64_t offset, size; };
  static constexpr char kMagic[9] = "IGDXPAK1";
  static constexpr std::uint64_t kMaxRaw = std::uint64_t{1} << 30;

  // Cabinet.dll of the system. `out` has the size of the text when expanding.
  static bool squeeze(bool pack, const std::vector<std::uint8_t> &in, std::vector<std::uint8_t> &out) {
    const HMODULE cabinet = LoadLibraryExW(L"cabinet.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!cabinet) return false;
    const auto get = [&](const char *name) { return reinterpret_cast<void *>(GetProcAddress(cabinet, name)); };
    const auto create = reinterpret_cast<decltype(&CreateCompressor)>(get(pack ? "CreateCompressor" : "CreateDecompressor"));
    const auto close = reinterpret_cast<decltype(&CloseCompressor)>(get(pack ? "CloseCompressor" : "CloseDecompressor"));
    const auto compress = reinterpret_cast<decltype(&Compress)>(get("Compress"));
    const auto expand = reinterpret_cast<decltype(&Decompress)>(get("Decompress"));
    COMPRESSOR_HANDLE handle = nullptr;
    bool ok = create && close && compress && expand && create(COMPRESS_ALGORITHM_LZMS, nullptr, &handle);
    if (ok) {
      SIZE_T size = 0;
      if (pack) {
        compress(handle, in.data(), in.size(), nullptr, 0, &size);
        out.resize(size);
        ok = compress(handle, in.data(), in.size(), out.data(), out.size(), &size) != FALSE;
      } else {
        ok = expand(handle, in.data(), in.size(), out.data(), out.size(), &size) != FALSE;
      }
      if (ok) out.resize(size);
      close(handle);
    }
    FreeLibrary(cabinet);
    return ok;
  }

  std::vector<Entry> index_;
  std::vector<Span> blobs_;
  std::vector<std::uint8_t> raw_;
};

}  // namespace coregs::core2
