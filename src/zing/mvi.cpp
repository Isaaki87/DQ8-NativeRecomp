// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "zing/mvi.hpp"

#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace alchemy::zing {
namespace {
constexpr std::uint64_t kSector = 2048;
std::uint32_t le32(const std::uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<std::uint32_t>(p[3]) << 24; }
}

std::vector<std::uint8_t> Movies::read(std::uint64_t at, std::uint64_t bytes) const {
    std::ifstream f(iso_, std::ios::binary);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(bytes));
    f.seekg(static_cast<std::streamoff>(at));
    if (!f.read(reinterpret_cast<char *>(out.data()), static_cast<std::streamsize>(bytes))) throw std::runtime_error("no se puede leer el disco del juego");
    return out;
}

// ISO 9660: la raíz está en el descriptor del sector 16. Solo se entra en /MOVIE.
void Movies::walk(std::uint32_t sector, std::uint32_t bytes, const std::string &inside, int depth) {
    if (depth > 4 || bytes > 1u << 20) throw std::runtime_error("directorio del disco ilegible");
    const auto d = read(sector * kSector, bytes);
    for (std::size_t o = 0; o + 33 < d.size();) {
        const std::size_t size = d[o];
        if (!size) { o = (o / kSector + 1) * kSector; continue; }
        if (o + size > d.size() || 33u + d[o + 32] > size) break;
        std::string name(d.begin() + static_cast<std::ptrdiff_t>(o + 33), d.begin() + static_cast<std::ptrdiff_t>(o + 33 + d[o + 32]));
        const std::uint32_t at = le32(&d[o + 2]), length = le32(&d[o + 10]);
        const bool folder = d[o + 25] & 2;
        o += size;
        if (name.size() == 1 && name[0] <= 1) continue;  // «.» y «..»
        name = name.substr(0, name.find(';'));
        if (folder) {
            if (depth || name == "MOVIE") walk(at, length, depth ? inside + name + "/" : "", depth + 1);
        } else if (depth && name.size() > 4 && name.ends_with(".MVI")) list_.push_back({inside + name.substr(0, name.size() - 4), at, length});
    }
}

const Movie *Movies::find(const std::string &name) const {
    const auto it = std::find_if(list_.begin(), list_.end(), [&](const Movie &m) { return m.name == name; });
    return it == list_.end() ? nullptr : &*it;
}

// Cada archivo va tapado con un XOR de 2048 bytes que se repite. Los paquetes van rellenos con ceros, así que en cada posición el byte más
// repetido es la clave, salvo en las que ocupa la cabecera común de los paquetes de sonido (ISO/IEC 13818-1), que es conocida.
Movies::Movies(const std::filesystem::path &iso) : iso_(iso) {
    const auto pvd = read(16 * kSector, kSector);
    if (std::string(pvd.begin() + 1, pvd.begin() + 6) != "CD001") throw std::runtime_error("el disco no es una ISO 9660");
    walk(le32(&pvd[156 + 2]), le32(&pvd[156 + 10]), "", 0);
    const Movie *sample = find("L5_CI_W");
    if (!sample) throw std::runtime_error("el disco no lleva las cinematicas esperadas");
    const auto m = read(sample->sector * kSector, sample->bytes / kSector * kSector);
    for (std::size_t i = 0; i < kSector; ++i) {
        std::array<std::uint32_t, 256> count{};
        for (std::size_t o = i; o < m.size(); o += kSector) ++count[m[o]];
        key_[i] = static_cast<std::uint8_t>(std::max_element(count.begin(), count.end()) - count.begin());
    }
    constexpr std::uint8_t known[8] = {0x01, 0xBD, 0x0F, 0xFA, 0x83, 0x80, 0x0A, 0x21};
    for (std::size_t i = 0; i < 8; ++i) key_[16 + i] ^= known[i];
    for (std::size_t i = 28; i < 33; ++i) key_[i] ^= 0xFF;
}

std::vector<std::uint8_t> Movies::video(const Movie &movie) const {
    auto b = read(movie.sector * kSector, movie.bytes);
    for (std::size_t i = 0; i < b.size(); ++i) b[i] ^= key_[i % kSector];
    std::vector<std::uint8_t> out;
    out.reserve(b.size() * 3 / 5);
    for (std::size_t o = 0; o + 14 <= b.size();) {
        if (b[o] || b[o + 1] || b[o + 2] != 1) throw std::runtime_error(movie.name + ": paquete ilegible");
        const std::uint8_t kind = b[o + 3];
        if (kind == 0xB9) break;
        if (kind == 0xBA) { o += 14 + (b[o + 13] & 7u); continue; }
        const std::size_t size = b[o + 4] << 8 | b[o + 5], skip = 3u + b[o + 8];
        if (o + 6 + size > b.size()) throw std::runtime_error(movie.name + ": paquete cortado");
        if (kind == 0xE0 && skip <= size) out.insert(out.end(), b.begin() + static_cast<std::ptrdiff_t>(o + 6 + skip), b.begin() + static_cast<std::ptrdiff_t>(o + 6 + size));
        o += 6 + size;
    }
    return out;
}

}
