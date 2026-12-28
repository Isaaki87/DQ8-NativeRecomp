// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>

#include "launcher/disc.hpp"
#include "launch/dq8_pal.hpp"
#include "util/files.hpp"
#include "util/sha256.hpp"

namespace alchemy::launcher {
namespace {
constexpr std::uint64_t kSector = 2048;
using Bytes = std::vector<std::uint8_t>;
std::uint32_t le32(const Bytes &b, std::size_t p) {
    if (p + 4 > b.size()) throw std::runtime_error("dato fuera de sitio en el disco");
    return b[p] | b[p + 1] << 8 | b[p + 2] << 16 | static_cast<std::uint32_t>(b[p + 3]) << 24;
}

class Disc {
public:
    struct File { std::uint32_t sector = 0, bytes = 0; bool folder = false; };
    explicit Disc(const std::filesystem::path &iso) : in_(iso, std::ios::binary) {
        if (!in_) throw std::runtime_error("no se puede abrir el disco");
        const Bytes pvd = read(16 * kSector, kSector);
        if (std::memcmp(pvd.data() + 1, "CD001", 5)) return;
        valid = true;
        list({le32(pvd, 158), le32(pvd, 166), true});
    }
    void list(const File &folder) {
        files.clear();
        const Bytes d = read(folder.sector * kSector, std::min(folder.bytes, 1u << 20));
        for (std::size_t o = 0; o + 33 < d.size();) {
            const std::size_t size = d[o];
            if (!size) { o = (o / kSector + 1) * kSector; continue; }
            if (o + size > d.size() || 33u + d[o + 32] > size) break;
            const std::string name(d.begin() + static_cast<std::ptrdiff_t>(o + 33), d.begin() + static_cast<std::ptrdiff_t>(o + 33 + d[o + 32]));
            files[name.substr(0, name.find(';'))] = {le32(d, o + 2), le32(d, o + 10), (d[o + 25] & 2) != 0};
            o += size;
        }
    }
    Bytes read(std::uint64_t at, std::uint64_t bytes) {
        Bytes b(static_cast<std::size_t>(bytes));
        in_.clear();
        if (!in_.seekg(static_cast<std::streamoff>(at)) || !in_.read(reinterpret_cast<char *>(b.data()), static_cast<std::streamsize>(bytes))) throw std::runtime_error("no se puede leer el disco");
        return b;
    }
    Bytes read(const File &f) { return read(f.sector * kSector, f.bytes); }
    bool valid = false;
    std::map<std::string, File> files;
private:
    std::ifstream in_;
};
}

DiscCheck check_disc(const std::filesystem::path &iso) {
    std::error_code ec;
    if (iso.empty() || !std::filesystem::is_regular_file(iso, ec)) return DiscCheck::missing;
    try {
        Disc d(iso);
        if (!d.valid || !d.files.contains("SYSTEM.CNF")) return DiscCheck::not_a_game;
        const Bytes cnf = d.read(d.files["SYSTEM.CNF"].sector * kSector, std::min(d.files["SYSTEM.CNF"].bytes, 4096u));
        const std::string text(cnf.begin(), cnf.end());
        if (text.find("SLES_539.74") == std::string::npos) return text.find("SLUS_212.07") != std::string::npos || text.find("SLPM_658.88") != std::string::npos ? DiscCheck::other_region : DiscCheck::other_game;
        if (!d.files.contains("SLES_539.74") || !d.files.contains("DATA.DAT") || !d.files.contains("DATA2.DAT")) return DiscCheck::damaged;
        const auto elf = d.read(d.files["SLES_539.74"]);
        if (util::hex(util::sha256(elf)) != launch::dq8_pal::kElfSha256) return DiscCheck::damaged;
        for (const char *name : {"DATA.DAT", "DATA2.DAT"})  // una copia cortada falla aquí y no a mitad de partida
            (void)d.read(d.files[name].sector * kSector + d.files[name].bytes / kSector * kSector - kSector, kSector);
        return DiscCheck::ok;
    } catch (const std::exception &) { return DiscCheck::unreadable; }
}

std::vector<std::uint8_t> read_disc_file(const std::filesystem::path &iso, const std::string &name) {
    Disc d(iso);
    for (std::size_t at = 0;;) {
        const auto slash = name.find('/', at);
        const auto f = d.files.find(name.substr(at, slash - at));
        if (f == d.files.end() || f->second.bytes > 64u << 20) throw std::runtime_error("falta " + name + " en el disco");
        if (slash == std::string::npos) return d.read(Disc::File(f->second));
        d.list(Disc::File(f->second)), at = slash + 1;
    }
}

std::filesystem::path find_disc(const std::filesystem::path &folder) {
    std::error_code ec;
    std::vector<std::filesystem::path> all;
    for (const auto &e : std::filesystem::directory_iterator(folder, ec)) {
        auto x = e.path().extension().string();
        std::transform(x.begin(), x.end(), x.begin(), [](char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
        if (x == ".iso") all.push_back(e.path());
    }
    std::sort(all.begin(), all.end());
    for (const auto &p : all) if (all.size() > 1 && check_disc(p) == DiscCheck::ok) return p;
    return all.empty() ? std::filesystem::path() : all.front();
}

Track::Track(const std::filesystem::path &iso, const std::string &name) {
    Disc d(iso);
    if (!d.files.contains("DATA2.HD6") || !d.files.contains("DATA2.DAT") || !d.files.contains("SLES_539.74")) throw std::runtime_error("el disco no lleva la musica esperada");
    // Índice HD6: cabecera de 13 enteros, trozos de nombre, nombres hechos con esos trozos y una entrada de 64 bits por fichero.
    const Bytes h = d.read(d.files["DATA2.HD6"]);
    if (h.size() < 52 || std::memcmp(h.data(), "HD6", 4) || le32(h, 48) != h.size()) throw std::runtime_error("indice de musica desconocido");
    std::vector<std::string> pieces{""};
    for (std::size_t p = le32(h, 4), end = p + le32(h, 8); p < end && p < h.size(); ++p) h[p] ? void(pieces.back() += static_cast<char>(h[p])) : void(pieces.emplace_back());
    const std::size_t names = le32(h, 20);
    std::uint64_t at = 0, bytes = 0;
    for (std::size_t p = le32(h, 40); p + 8 <= h.size() && !bytes; p += 8) {
        const std::uint64_t v = le32(h, p) | static_cast<std::uint64_t>(le32(h, p + 4)) << 32;
        std::string s;
        for (std::size_t q = names + (v & 0x3FFFF); q + 1 < h.size() && h[q] && s.size() < 260;) {
            std::size_t c = h[q++];
            if (c & 0x80) c = (c & 0x7F) | static_cast<std::size_t>(h[q++]) << 7;
            if (c < pieces.size()) s += pieces[c];
        }
        if (s == name) at = d.files["DATA2.DAT"].sector * kSector + (v >> 18 & 0x3FFFFF) * kSector, bytes = (v >> 40) * 16;
    }
    if (!bytes || bytes > 64u << 20) throw std::runtime_error("el disco no tiene la pista " + name);
    data_ = d.read(at, bytes);
    constexpr std::uint32_t head[4] = {0x1000, 0x144E, 0x19C5, 0x20B4};  // la tabla de escalas se busca por su principio
    const Bytes elf = d.read(d.files["SLES_539.74"]);
    for (std::size_t p = 0; p + 128 <= elf.size() && !scale_[0]; p += 4) if (!std::memcmp(elf.data() + p, head, sizeof head)) std::memcpy(scale_.data(), elf.data() + p, 128);
    if (!scale_[0] || data_.size() < 64 || std::memcmp(data_.data(), "RIFF", 4) || (data_[20] | data_[21] << 8) != 0x555) throw std::runtime_error("pista en un formato desconocido");
    channels_ = data_[22], rate_ = le32(data_, 24);
    if (channels_ != 2 || rate_ != 48000) throw std::runtime_error("la pista no es estereo a 48 kHz");
    std::uint32_t loop = 0;
    for (std::size_t p = 12; !first_;) {
        const std::uint32_t n = le32(data_, p + 4);
        if (!std::memcmp(data_.data() + p, "pflt", 4)) filters_ = p + 16;
        if (!std::memcmp(data_.data() + p, "ctrl", 4) && le32(data_, p + 8)) loop = le32(data_, p + 12);
        if (!std::memcmp(data_.data() + p, "data", 4)) first_ = p + 8, blocks_ = std::min<std::size_t>(n, data_.size() - first_) / 36;
        p += 8 + std::size_t{n};
    }
    if (!blocks_ || !filters_ || filters_ + 32 * 12 > data_.size()) throw std::runtime_error("pista incompleta");
    loop_ = loop / 32 < blocks_ ? loop / 32 : 0;
}

void Track::block() {
    if (at_ == blocks_) at_ = loop_, std::memset(history_, 0, sizeof history_);
    for (int c = 0; c < 2; ++c) {
        const std::size_t p = first_ + (at_ * 2 + static_cast<std::size_t>(c)) * 18;
        const unsigned head = data_[p] | data_[p + 1] << 8;
        const std::size_t f = filters_ + (head >> 10 & 31) * 12;
        const auto s32 = [&](std::size_t q) { return static_cast<std::int64_t>(static_cast<std::int32_t>(le32(data_, q))); };
        const std::int64_t f0 = s32(f), f1 = s32(f + 4), f2 = s32(f + 8), up = scale_[head >> 5 & 31], down = scale_[head & 31];
        auto &h = history_[c];
        for (std::size_t i = 0; i < 32; ++i) {
            const int nibble = data_[p + 2 + i / 2] >> (~i & 1) * 4 & 15, s = nibble - (nibble & 8) * 2;
            const std::int64_t v = std::clamp<std::int64_t>((s * (s > 0 ? up : down) - (h[0] * f0 + h[1] * f1 + h[2] * f2)) >> 12, -32768, 32767);
            h[2] = h[1], h[1] = h[0], h[0] = v, out_[i * 2 + static_cast<std::size_t>(c)] = static_cast<std::int16_t>(v);
        }
    }
    ++at_, used_ = 0;
}

std::size_t Track::read(std::int16_t *stereo, std::size_t frames) {
    for (std::size_t i = 0; i < frames; ++i) {
        if (used_ == 32) block();
        stereo[i * 2] = out_[used_ * 2], stereo[i * 2 + 1] = out_[used_ * 2 + 1], ++used_;
    }
    return frames;
}

}
