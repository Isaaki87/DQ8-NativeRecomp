// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "save/adventure_save.hpp"
#include "save/lz4_block.hpp"

#define XXH_INLINE_ALL
#include "xxhash.h"

#include <string_view>
#include <utility>
#include <algorithm>
#include <cstring>

namespace alchemy::save {
namespace {

constexpr char kMagic[8] = {'A', 'L', 'C', 'H', 'S', 'A', 'V', 'E'};
constexpr std::uint32_t kFormat = 1;
constexpr std::uint32_t kBlock = 1u << 20;
constexpr std::uint64_t kMaxRaw = 256u << 20, kMaxFile = 300u << 20;
constexpr const char *kExtension = ".alcsave";

[[noreturn]] void fail(const std::string &why) { throw std::runtime_error(why); }

struct Out {
    util::Bytes data;
    void raw(const void *p, std::size_t n) { const auto *b = static_cast<const std::uint8_t *>(p); data.insert(data.end(), b, b + n); }
    void u32(std::uint32_t v) { for (int i = 0; i < 4; ++i) data.push_back(static_cast<std::uint8_t>(v >> (8 * i))); }
    void u64(std::uint64_t v) { u32(static_cast<std::uint32_t>(v)), u32(static_cast<std::uint32_t>(v >> 32)); }
    void text(const std::string &s) {
        if (s.size() > 255) fail("texto demasiado largo en la cabecera");
        data.push_back(static_cast<std::uint8_t>(s.size())), raw(s.data(), s.size());
    }
};
struct In {
    std::span<const std::uint8_t> data;
    std::size_t at = 0;
    void raw(void *p, std::size_t n) {
        if (n > data.size() - at) fail("el estado esta cortado");
        std::memcpy(p, data.data() + at, n), at += n;
    }
    std::uint32_t u32() { std::uint8_t b[4]; raw(b, 4); return b[0] | b[1] << 8 | b[2] << 16 | static_cast<std::uint32_t>(b[3]) << 24; }
    std::uint64_t u64() { const std::uint64_t low = u32(); return low | std::uint64_t{u32()} << 32; }
    std::string text() { std::uint8_t n; raw(&n, 1); std::string s(n, '\0'); raw(s.data(), n); return s; }
};

struct Header {
    Info info;
    Hash128 payload;
    std::size_t bytes;
};

Header read_header(std::span<const std::uint8_t> file, std::uint64_t file_bytes) {
    In in{file};
    char magic[8];
    in.raw(magic, 8);
    if (std::memcmp(magic, kMagic, 8) != 0) fail("no es un estado de Adventure Save");
    if (const std::uint32_t f = in.u32(); f != kFormat) fail("el estado usa el formato " + std::to_string(f) + ", que esta version no conoce");
    Header h;
    Info &i = h.info;
    i.identity.serial = in.text(), i.identity.region = in.text(), i.identity.runtime = in.text();
    i.identity.state_version = in.u32();
    in.raw(i.identity.elf.data(), 32);
    i.card.present = in.u32() != 0;
    in.raw(i.card.hash.data(), 16);
    i.vblank = in.u64(), i.console_clock = static_cast<std::int64_t>(in.u64()), i.saved_at = static_cast<std::int64_t>(in.u64());
    i.profile = in.text();
    i.raw_bytes = in.u64(), i.stored_bytes = in.u64();
    in.raw(h.payload.data(), 16);
    const std::size_t signed_bytes = in.at;
    Hash128 seal;
    in.raw(seal.data(), 16);
    if (seal != hash128(file.first(signed_bytes))) fail("la cabecera del estado esta danada");
    h.bytes = in.at;
    if (i.raw_bytes > kMaxRaw || i.stored_bytes != file_bytes - h.bytes) fail("el estado esta cortado o le sobran datos");
    return h;
}

}

Hash128 hash128(std::span<const std::uint8_t> data) {
    XXH128_canonical_t c;
    XXH128_canonicalFromHash(&c, XXH3_128bits(data.data(), data.size()));
    Hash128 out;
    std::memcpy(out.data(), c.digest, 16);
    return out;
}

CardPrint print_card(const std::vector<std::uint8_t> *image) { return image ? CardPrint{true, hash128(*image)} : CardPrint{}; }

util::Bytes pack(const Info &info, std::span<const std::uint8_t> state) {
    util::Bytes blocks;
    for (std::size_t at = 0; at < state.size(); at += kBlock) {
        const auto part = state.subspan(at, std::min<std::size_t>(kBlock, state.size() - at));
        const auto packed = lz4_compress(part);
        const bool plain = packed.size() >= part.size();  // el bit alto marca un bloque sin comprimir
        const std::span<const std::uint8_t> body = plain ? part : std::span<const std::uint8_t>(packed);
        Out size;
        size.u32(static_cast<std::uint32_t>(body.size()) | (plain ? 0x80000000u : 0));
        blocks.insert(blocks.end(), size.data.begin(), size.data.end());
        blocks.insert(blocks.end(), body.begin(), body.end());
    }
    Out out;
    out.raw(kMagic, 8), out.u32(kFormat);
    out.text(info.identity.serial), out.text(info.identity.region), out.text(info.identity.runtime);
    out.u32(info.identity.state_version), out.raw(info.identity.elf.data(), 32);
    out.u32(info.card.present), out.raw(info.card.hash.data(), 16);
    out.u64(info.vblank), out.u64(static_cast<std::uint64_t>(info.console_clock)), out.u64(static_cast<std::uint64_t>(info.saved_at));
    out.text(info.profile);
    out.u64(state.size()), out.u64(blocks.size());
    const Hash128 payload = hash128(state);
    out.raw(payload.data(), 16);
    const Hash128 seal = hash128(out.data);
    out.raw(seal.data(), 16);
    out.data.insert(out.data.end(), blocks.begin(), blocks.end());
    return std::move(out.data);
}

Info inspect(std::span<const std::uint8_t> file) { return read_header(file, file.size()).info; }
Info inspect(std::span<const std::uint8_t> head, std::uint64_t file_bytes) { return read_header(head, file_bytes).info; }

util::Bytes unpack(std::span<const std::uint8_t> file, Info &info) {
    const Header h = read_header(file, file.size());
    util::Bytes state(static_cast<std::size_t>(h.info.raw_bytes));
    In in{file, h.bytes};
    for (std::size_t at = 0; at < state.size(); at += kBlock) {
        const std::uint32_t word = in.u32(), bytes = word & 0x7FFFFFFFu;
        const auto part = std::span(state).subspan(at, std::min<std::size_t>(kBlock, state.size() - at));
        if (bytes > file.size() - in.at) fail("el estado esta cortado");
        const auto body = file.subspan(in.at, bytes);
        in.at += bytes;
        if (word >> 31 ? bytes != part.size() : !lz4_decompress(body, part)) fail("el contenido del estado esta danado");
        if (word >> 31) std::copy(body.begin(), body.end(), part.begin());
    }
    if (in.at != file.size() || hash128(state) != h.payload) fail("el contenido del estado esta danado");
    info = h.info;
    return state;
}

namespace {
// Traducciones del VU1 anteriores cuyos estados valen en la actual, de {vieja, nueva}. Solo entran las que leen y escriben el mismo estado, comprobado
// con los del banco (docs/INFORME_OPERACION_OOMPH_F4_CLAUDE.md): la de F4 corrige cuándo llega el resultado de la EFU dentro de un programa, y un
// estado nunca se toma a mitad de uno.
constexpr std::pair<std::string_view, std::string_view> kSameStates[] = {{"+vu1-69d9de929a17b7e6", "+vu1-626668fd313cd93d"}};

bool same_runtime(std::string saved, const std::string &here) {
    for (const auto &[old, now] : kSameStates)
        if (const auto at = saved.find(old); at != std::string::npos) saved.replace(at, old.size(), now);
    return saved == here;
}
}

std::optional<std::string> refuse_reason(const Info &info, const Identity &here, const CardPrint &card) {
    const Identity &i = info.identity;
    if (i.serial != here.serial || i.region != here.region) return "el estado es de " + i.serial + " " + i.region;
    if (i.elf != here.elf) return "el estado se hizo con otro ejecutable del juego";
    if (i.state_version != here.state_version || !same_runtime(i.runtime, here.runtime)) return "el estado se hizo con otra version del runtime (" + i.runtime + ")";
    if (!(info.card == card)) return "la tarjeta de memoria ha cambiado desde que se hizo el estado; cargarlo podria danar partidas posteriores";
    return std::nullopt;
}

bool Slots::valid(const std::string &slot) {
    if (slot == "rapido" || slot == "suspension") return true;
    return !slot.empty() && slot.size() <= 2 && slot[0] != '0' && std::all_of(slot.begin(), slot.end(), [](char c) { return c >= '0' && c <= '9'; });
}

std::filesystem::path Slots::path(const std::string &slot) const {
    if (!valid(slot)) fail("ranura no valida: " + slot);
    return dir_ / (slot + kExtension);
}

bool Slots::exists(const std::string &slot) const { std::error_code ec; return std::filesystem::exists(path(slot), ec); }

void Slots::store(const std::string &slot, std::span<const std::uint8_t> file, bool overwrite) const {
    const auto target = path(slot);
    const bool special = slot == "rapido" || slot == "suspension";
    if (exists(slot) && special) {
        // Copia, no renombrado: la ranura existe en todo momento aunque falle la escritura nueva.
        auto old = target;
        old += ".anterior";
        util::write_atomic(old, util::read_file(target, kMaxFile), util::Overwrite::yes);
    }
    util::write_atomic(target, file, overwrite || special ? util::Overwrite::yes : util::Overwrite::no);
}

util::Bytes Slots::read(const std::string &slot) const { return util::read_file(path(slot), kMaxFile); }

std::vector<std::string> Slots::list() const {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto &e : std::filesystem::directory_iterator(dir_, ec))
        if (e.path().extension() == kExtension && valid(util::to_utf8(e.path().stem()))) out.push_back(util::to_utf8(e.path().stem()));
    std::sort(out.begin(), out.end(), [](const auto &a, const auto &b) { return a.size() != b.size() ? a.size() < b.size() : a < b; });
    return out;
}

}
