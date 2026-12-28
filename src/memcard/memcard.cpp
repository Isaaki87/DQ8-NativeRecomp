// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "memcard/memcard.hpp"
#include "util/files.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstring>
#include <stdexcept>

namespace alchemy::memcard {
namespace {

constexpr std::uint32_t kCluster = 1024, kPagesPerCluster = 2, kPagesPerBlock = 16, kClusters = 8192;
constexpr std::uint32_t kUsed = 0x80000000u, kEnd = 0xFFFFFFFFu, kFree = 0x7FFFFFFFu;
constexpr std::uint32_t kEntry = 512;
constexpr std::uint16_t kExists = 0x8000, kDir = 0x0020, kFile = 0x0010;
// Reparto de una tarjeta de 8 MB, el mismo que deja el formateo del propio juego (docs/LANZADOR_F2.md).
constexpr std::uint32_t kAllocOffset = 41, kAllocEnd = 8135, kIfc = 8, kFatFirst = 9, kFatClusters = 32;
constexpr char kMagic[] = "Sony PS2 Memory Card Format 1.2.0.0";
constexpr std::uint64_t kMaxFile = 8u << 20;

std::uint32_t get32(const std::uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<std::uint32_t>(p[3]) << 24; }
std::uint16_t get16(const std::uint8_t *p) { return static_cast<std::uint16_t>(p[0] | p[1] << 8); }
void put32(std::uint8_t *p, std::uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = static_cast<std::uint8_t>(v >> (8 * i)); }
void put16(std::uint8_t *p, std::uint16_t v) { p[0] = static_cast<std::uint8_t>(v), p[1] = static_cast<std::uint8_t>(v >> 8); }

[[noreturn]] void fail(const std::string &why) { throw std::runtime_error(why); }

bool good_name(std::string_view name) {
    if (name.empty() || name.size() > 31 || name == "." || name == "..") return false;
    return std::all_of(name.begin(), name.end(), [](unsigned char c) { return c > 0x20 && c < 0x7F && c != '/' && c != '\\' && c != ':' && c != '*' && c != '?'; });
}

void write_entry(std::uint8_t *p, std::uint16_t mode, std::uint32_t length, const Stamp &created, std::uint32_t first, std::uint32_t index, const Stamp &modified, std::string_view name) {
    std::memset(p, 0, kEntry);
    put16(p, mode);
    put32(p + 4, length);
    std::copy(created.begin(), created.end(), p + 8);
    put32(p + 16, first);
    put32(p + 20, index);
    std::copy(modified.begin(), modified.end(), p + 24);
    std::memcpy(p + 0x40, name.data(), std::min<std::size_t>(name.size(), 31));
}

std::string entry_name(const std::uint8_t *p) {
    const char *s = reinterpret_cast<const char *>(p + 0x40);
    return std::string(s, std::find(s, s + 32, '\0'));
}

void seal(std::uint8_t *page) {
    for (int i = 0; i < 4; ++i) {
        const auto e = ecc128(std::span<const std::uint8_t, 128>(page + 128 * i, 128));
        std::copy(e.begin(), e.end(), page + kPageData + 3 * i);
    }
    std::memset(page + kPageData + 12, 0, 4);
}

}

std::array<std::uint8_t, 3> ecc128(std::span<const std::uint8_t, 128> chunk) {
    static constexpr std::uint8_t masks[7] = {0x55, 0x33, 0x0F, 0x00, 0xAA, 0xCC, 0xF0};
    std::uint8_t column = 0x77, low = 0x7F, high = 0x7F;
    for (unsigned i = 0; i < 128; ++i) {
        const std::uint8_t b = chunk[i];
        for (int k = 0; k < 7; ++k) column ^= static_cast<std::uint8_t>((std::popcount(static_cast<unsigned>(b & masks[k])) & 1) << k);
        if (std::popcount(static_cast<unsigned>(b)) & 1) low ^= static_cast<std::uint8_t>(~i & 0x7F), high ^= static_cast<std::uint8_t>(i);
    }
    return {column, low, high};
}

struct Card::Entry {
    std::uint16_t mode;
    std::uint32_t length, first;
    Stamp created, modified;
    std::string name;
    std::uint32_t index;
};

Card Card::formatted() {
    Card c;
    c.raw_.assign(kRawBytes, 0xFF);
    std::uint8_t super[kCluster];
    std::memset(super, 0, sizeof super);
    std::memcpy(super, kMagic, sizeof kMagic - 1);
    put16(super + 0x28, kPageData);
    put16(super + 0x2A, kPagesPerCluster);
    put16(super + 0x2C, kPagesPerBlock);
    put16(super + 0x2E, 0xFF00);
    put32(super + 0x30, kClusters);
    put32(super + 0x34, kAllocOffset);
    put32(super + 0x38, kAllocEnd);
    put32(super + 0x3C, 0);
    put32(super + 0x40, 1023);
    put32(super + 0x44, 1022);
    put32(super + 0x50, kIfc);
    std::memset(super + 0xD0, 0xFF, 128);
    super[0x150] = 2;
    super[0x151] = 0x2B;
    c.put_cluster(0, super);
    c.alloc_offset_ = kAllocOffset, c.alloc_end_ = kAllocEnd, c.ifc_ = {}, c.ifc_[0] = kIfc;

    std::vector<std::uint8_t> table(kCluster, 0xFF);
    for (std::uint32_t i = 0; i < kFatClusters; ++i) put32(table.data() + 4 * i, kFatFirst + i);
    c.put_cluster(kIfc, table);
    for (std::uint32_t i = 0; i < kFatClusters; ++i) {
        for (std::uint32_t k = 0; k < 256; ++k) put32(table.data() + 4 * k, i * 256 + k < kAllocEnd ? kFree : kEnd);
        if (!i) put32(table.data(), kEnd);
        c.put_cluster(kFatFirst + i, table);
    }
    std::uint8_t root[kCluster];
    write_entry(root, 0x8427, 2, {}, 0, 0, {}, ".");
    write_entry(root + kEntry, 0xA426, 0, {}, 0, 0, {}, "..");
    c.put_cluster(kAllocOffset, root);
    return c;
}

Card Card::parse(std::span<const std::uint8_t> image) {
    Card c;
    if (image.size() == kRawBytes) c.raw_.assign(image.begin(), image.end());
    else if (image.size() == kPlainBytes) {
        c.raw_.assign(kRawBytes, 0);
        for (std::size_t p = 0; p < kPages; ++p) {
            std::copy_n(image.data() + p * kPageData, kPageData, c.raw_.data() + p * kPageRaw);
            seal(c.raw_.data() + p * kPageRaw);
        }
    } else fail("no tiene el tamano de una tarjeta de 8 MB");
    const std::uint8_t *s = c.raw_.data();
    if (std::memcmp(s, "Sony PS2 Memory Card Format ", 28) != 0) fail("la tarjeta no esta formateada");
    if (get16(s + 0x28) != kPageData || get16(s + 0x2A) != kPagesPerCluster || get16(s + 0x2C) != kPagesPerBlock || get32(s + 0x30) != kClusters) fail("la geometria de la tarjeta no es la de 8 MB");
    c.alloc_offset_ = get32(s + 0x34), c.alloc_end_ = get32(s + 0x38);
    if (c.alloc_offset_ >= kClusters || c.alloc_end_ > kClusters - c.alloc_offset_ || !c.alloc_end_ || get32(s + 0x3C)) fail("el reparto de la tarjeta no es valido");
    for (int i = 0; i < 32; ++i) {
        c.ifc_[i] = get32(s + 0x50 + 4 * i);
        if (c.ifc_[i] >= kClusters && c.ifc_[i] != kEnd) fail("la tabla de asignacion apunta fuera de la tarjeta");
    }
    c.check();
    return c;
}

Card Card::open(const std::filesystem::path &path) { return parse(util::read_file(path, kRawBytes)); }

std::vector<std::uint8_t> Card::cluster(std::uint32_t n) const {
    if (n >= kClusters) fail("la tarjeta esta danada: cluster fuera de rango");
    std::vector<std::uint8_t> out(kCluster);
    for (std::uint32_t p = 0; p < kPagesPerCluster; ++p) std::copy_n(raw_.data() + (n * kPagesPerCluster + p) * kPageRaw, kPageData, out.data() + p * kPageData);
    return out;
}

void Card::put_cluster(std::uint32_t n, std::span<const std::uint8_t> data) {
    if (n >= kClusters || data.size() != kCluster) fail("la tarjeta esta danada: cluster fuera de rango");
    for (std::uint32_t p = 0; p < kPagesPerCluster; ++p) {
        std::uint8_t *page = raw_.data() + (n * kPagesPerCluster + p) * kPageRaw;
        std::copy_n(data.data() + p * kPageData, kPageData, page);
        seal(page);
    }
}

std::uint32_t Card::fat(std::uint32_t n) const {
    if (n >= alloc_end_) fail("la tarjeta esta danada: cadena fuera de rango");
    const auto indirect = cluster(ifc_[n / 65536]);
    return get32(cluster(get32(indirect.data() + n / 256 % 256 * 4)).data() + n % 256 * 4);
}

void Card::set_fat(std::uint32_t n, std::uint32_t value) {
    if (n >= alloc_end_) fail("la tarjeta esta danada: cadena fuera de rango");
    const std::uint32_t at = get32(cluster(ifc_[n / 65536]).data() + n / 256 % 256 * 4);
    auto table = cluster(at);
    put32(table.data() + n % 256 * 4, value);
    put_cluster(at, table);
}

std::vector<std::uint32_t> Card::chain(std::uint32_t first) const {
    std::vector<std::uint32_t> out;
    for (std::uint32_t c = first;;) {
        if (out.size() > kClusters) fail("la tarjeta esta danada: cadena circular");
        out.push_back(c);
        const std::uint32_t next = fat(c);
        if (next == kEnd) return out;
        if (!(next & kUsed)) fail("la tarjeta esta danada: cadena cortada");
        c = next & ~kUsed;
    }
}

std::uint32_t Card::allocate() {
    for (; next_free_ < alloc_end_; ++next_free_)
        if (!(fat(next_free_) & kUsed)) {
            set_fat(next_free_, kEnd);
            return next_free_;
        }
    fail("no hay sitio libre en la tarjeta");
}

std::vector<std::uint8_t> Card::read_chain(std::uint32_t first, std::uint64_t bytes) const {
    if (!bytes) return {};
    const auto clusters = chain(first);
    if (clusters.size() * std::uint64_t{kCluster} < bytes) fail("la tarjeta esta danada: fichero incompleto");
    std::vector<std::uint8_t> out;
    out.reserve(static_cast<std::size_t>(bytes) + kCluster);
    for (const std::uint32_t c : clusters) {
        if (out.size() >= bytes) break;
        const auto part = cluster(alloc_offset_ + c);
        out.insert(out.end(), part.begin(), part.end());
    }
    out.resize(static_cast<std::size_t>(bytes));
    return out;
}

std::uint32_t Card::write_chain(std::span<const std::uint8_t> data) {
    std::uint32_t first = kEnd, previous = kEnd;
    for (std::size_t at = 0; at < data.size(); at += kCluster) {
        const std::uint32_t c = allocate();
        std::vector<std::uint8_t> part(kCluster, 0);
        std::copy_n(data.data() + at, std::min<std::size_t>(kCluster, data.size() - at), part.data());
        put_cluster(alloc_offset_ + c, part);
        if (previous == kEnd) first = c;
        else set_fat(previous, c | kUsed);
        previous = c;
    }
    return first;
}

void Card::release(std::uint32_t first) {
    if (first == kEnd) return;
    for (const std::uint32_t c : chain(first)) set_fat(c, kFree), next_free_ = std::min(next_free_, c);
}

std::uint32_t Card::root_count() const { return get32(cluster(alloc_offset_).data() + 4); }

std::vector<Card::Entry> Card::directory(std::uint32_t first, std::uint32_t count) const {
    if (count > kClusters * 2) fail("la tarjeta esta danada: directorio imposible");
    const auto data = read_chain(first, std::uint64_t{count} * kEntry);
    std::vector<Entry> out;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint8_t *p = data.data() + i * kEntry;
        Entry e{get16(p), get32(p + 4), get32(p + 16), {}, {}, entry_name(p), i};
        std::copy_n(p + 8, 8, e.created.begin());
        std::copy_n(p + 24, 8, e.modified.begin());
        if ((e.mode & kExists) && i >= 2) out.push_back(std::move(e));
    }
    return out;
}

std::optional<std::uint32_t> Card::find(std::string_view name) const {
    for (const Entry &e : directory(0, root_count()))
        if (e.name == name) return e.index;
    return std::nullopt;
}

bool Card::contains(std::string_view name) const { return find(name).has_value(); }

std::vector<SaveInfo> Card::saves() const {
    std::vector<SaveInfo> out;
    for (const Entry &e : directory(0, root_count())) {
        if (!(e.mode & kDir)) continue;
        SaveInfo info{e.name};
        for (const Entry &f : directory(e.first, e.length)) ++info.files, info.bytes += f.length;
        out.push_back(std::move(info));
    }
    return out;
}

std::uint64_t Card::free_bytes() const {
    std::uint64_t n = 0;
    for (std::uint32_t i = 0; i < alloc_end_; ++i) n += !(fat(i) & kUsed);
    return n * kCluster;
}

Save Card::extract(std::string_view name) const {
    for (const Entry &e : directory(0, root_count())) {
        if (e.name != name || !(e.mode & kDir)) continue;
        Save s{e.name, e.mode, e.created, e.modified, {}};
        for (const Entry &f : directory(e.first, e.length)) {
            if (f.mode & kDir) fail("la partida contiene una carpeta y no se sabe copiar");
            s.files.push_back({f.name, f.mode, f.created, f.modified, read_chain(f.first, f.length)});
        }
        return s;
    }
    fail("la tarjeta no tiene la partida " + std::string(name));
}

void Card::put_root_entry(std::uint32_t index, std::span<const std::uint8_t> entry) {
    const std::uint32_t at = alloc_offset_ + chain(0).at(index / 2);
    auto data = cluster(at);
    std::copy(entry.begin(), entry.end(), data.begin() + index % 2 * kEntry);
    put_cluster(at, data);
}

// Reutiliza el hueco de una entrada borrada o alarga el directorio raíz.
std::uint32_t Card::append_root_slot() {
    const std::uint32_t count = root_count();
    const auto data = read_chain(0, std::uint64_t{count} * kEntry);
    for (std::uint32_t i = 2; i < count; ++i)
        if (!(get16(data.data() + i * kEntry) & kExists)) return i;
    const auto clusters = chain(0);
    if (count / 2 >= clusters.size()) {
        const std::uint32_t c = allocate();
        put_cluster(alloc_offset_ + c, std::vector<std::uint8_t>(kCluster, 0));
        set_fat(clusters.back(), c | kUsed);
    }
    auto first = cluster(alloc_offset_);
    put32(first.data() + 4, count + 1);
    put_cluster(alloc_offset_, first);
    return count;
}

void Card::insert(const Save &save, bool replace) {
    if (!good_name(save.name)) fail("nombre de partida no valido");
    Card work = *this;  // se trabaja en una copia: si algo falla a medias, esta tarjeta sigue intacta
    work.next_free_ = 0;
    std::uint32_t index;
    if (const auto old = work.find(save.name)) {
        if (!replace) fail("la tarjeta ya tiene la partida " + save.name + "; no se sobrescribe");
        index = *old;
        for (const Entry &e : work.directory(0, work.root_count())) {
            if (e.index != index) continue;
            for (const Entry &f : work.directory(e.first, e.length))
                if (f.length) work.release(f.first);
            work.release(e.first);
        }
    } else index = work.append_root_slot();

    std::vector<std::uint8_t> dir((save.files.size() + 2) * kEntry);
    write_entry(dir.data(), 0x8427, 0, save.created, 0, index, save.modified, ".");
    write_entry(dir.data() + kEntry, 0x8427, 0, save.created, 0, 0, save.created, "..");
    // El directorio se reserva antes que sus ficheros, como hace la consola.
    const std::uint32_t first = work.write_chain(dir);
    for (std::size_t i = 0; i < save.files.size(); ++i) {
        const File &f = save.files[i];
        if (!good_name(f.name)) fail("nombre de fichero no valido en la partida");
        write_entry(dir.data() + (i + 2) * kEntry, f.mode, static_cast<std::uint32_t>(f.data.size()), f.created, work.write_chain(f.data), 0, f.modified, f.name);
    }
    const auto clusters = work.chain(first);
    dir.resize(clusters.size() * kCluster);
    for (std::size_t i = 0; i < clusters.size(); ++i) work.put_cluster(work.alloc_offset_ + clusters[i], std::span(dir).subspan(i * kCluster, kCluster));
    std::uint8_t entry[kEntry];
    write_entry(entry, save.mode, static_cast<std::uint32_t>(save.files.size() + 2), save.created, first, 0, save.modified, save.name);
    work.put_root_entry(index, entry);
    work.check();
    raw_ = std::move(work.raw_);
}

void Card::check() const {
    if (root_count() < 2) fail("la tarjeta esta danada: directorio raiz vacio");
    for (const Entry &e : directory(0, root_count()))
        if (e.mode & kDir)
            for (const Entry &f : directory(e.first, e.length))
                if (f.length && chain(f.first).size() * std::uint64_t{kCluster} < f.length) fail("la tarjeta esta danada: fichero incompleto");
}

std::size_t Card::bad_ecc_pages() const {
    std::size_t bad = 0;
    for (std::size_t p = 0; p < kPages; ++p) {
        const std::uint8_t *page = raw_.data() + p * kPageRaw;
        if (std::all_of(page, page + kPageRaw, [](std::uint8_t b) { return b == 0xFF; })) continue;  // borrada
        std::uint8_t copy[kPageRaw];
        std::memcpy(copy, page, sizeof copy);
        seal(copy);
        bad += std::memcmp(copy + kPageData, page + kPageData, 12) != 0;
    }
    return bad;
}

std::optional<int> dq8_log(std::string_view save) {
    const std::string prefix = std::string(kDq8Prefix) + "dq8_";
    if (!save.starts_with(prefix)) return std::nullopt;
    const std::string_view digits = save.substr(prefix.size());
    int n = -1;
    const auto [end, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), n);
    if (ec != std::errc{} || end != digits.data() + digits.size() || n < 0 || n >= kDq8Logs || std::to_string(n) != digits) return std::nullopt;
    return n;
}

std::string dq8_save_name(int log) { return std::string(kDq8Prefix) + "dq8_" + std::to_string(log); }

void require_dq8_pal(const Save &save) {
    if (!save.name.starts_with(kDq8Prefix)) fail("la partida " + save.name + " no es de Dragon Quest VIII PAL (SLES-53974)");
    if (!dq8_log(save.name)) fail("la partida " + save.name + " no es un diario de aventura de DQ8");
    const auto has = [&](std::string_view n) { return std::any_of(save.files.begin(), save.files.end(), [&](const File &f) { return f.name == n && !f.data.empty(); }); };
    if (!has("icon.sys") || !has(save.name)) fail("la partida " + save.name + " esta incompleta");
}

std::vector<std::uint8_t> to_psu(const Save &save) {
    std::vector<std::uint8_t> out;
    const auto entry = [&](std::uint16_t mode, std::size_t length, const Stamp &c, const Stamp &m, std::string_view name) {
        out.resize(out.size() + kEntry);
        write_entry(out.data() + out.size() - kEntry, mode, static_cast<std::uint32_t>(length), c, 0, 0, m, name);
    };
    entry(save.mode, save.files.size() + 2, save.created, save.modified, save.name);
    entry(0x8427, 0, save.created, save.modified, ".");
    entry(0x8427, 0, save.created, save.modified, "..");
    for (const File &f : save.files) {
        entry(f.mode, f.data.size(), f.created, f.modified, f.name);
        out.insert(out.end(), f.data.begin(), f.data.end());
        out.resize(out.size() + (kCluster - f.data.size() % kCluster) % kCluster);
    }
    return out;
}

Save from_psu(std::span<const std::uint8_t> d) {
    if (d.size() < 3 * kEntry) fail("no es un fichero .psu");
    const auto stamp = [&](std::size_t at) { Stamp s; std::copy_n(d.data() + at, 8, s.begin()); return s; };
    const std::uint32_t count = get32(d.data() + 4);
    if ((get16(d.data()) & (kExists | kDir)) != (kExists | kDir) || count < 2 || count > 1024) fail("no es un fichero .psu");
    Save save{entry_name(d.data()), get16(d.data()), stamp(8), stamp(24), {}};
    std::size_t at = 3 * kEntry;
    for (std::uint32_t i = 2; i < count; ++i) {
        if (d.size() - at < kEntry) fail("el fichero .psu esta cortado");
        const std::uint16_t mode = get16(d.data() + at);
        const std::uint32_t length = get32(d.data() + at + 4);
        if ((mode & kDir) || !(mode & kFile)) fail("el fichero .psu contiene algo que no es un fichero");
        File f{entry_name(d.data() + at), mode, stamp(at + 8), stamp(at + 24), {}};
        at += kEntry;
        if (length > kMaxFile || d.size() - at < length) fail("el fichero .psu esta cortado");
        f.data.assign(d.data() + at, d.data() + at + length);
        at = std::min<std::size_t>(d.size(), at + (length + kCluster - 1) / kCluster * std::size_t{kCluster});
        save.files.push_back(std::move(f));
    }
    if (!good_name(save.name)) fail("el fichero .psu tiene un nombre de partida no valido");
    return save;
}

}
