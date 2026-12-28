// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "zing/store.hpp"
#include "util/sha256.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#endif

namespace alchemy::zing {
namespace fs = std::filesystem;
namespace {
constexpr char kMagic[8] = {'A', 'L', 'C', 'Z', 'I', 'N', 'G', '1'};
constexpr std::uint64_t kMostBlock = 256u << 20, kMostText = 64u << 20;

bool safe_name(const std::string &s) {  // letras, cifras, guion bajo y una barra como mucho entre dos partes
    if (s.empty() || s.size() > 64 || s.front() == '/' || s.back() == '/' || std::count(s.begin(), s.end(), '/') > 1) return false;
    return std::all_of(s.begin(), s.end(), [](unsigned char c) { return c == '/' || c == '_' || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z'); });
}
bool hash_text(const std::string &s) { return s.size() == 64 && s.find_first_not_of("0123456789abcdef") == std::string::npos; }
// La de Windows usa las instrucciones del procesador si las tiene: los bloques 4K pesan decenas de megas. El resultado es el mismo.
std::string hash_of(std::span<const std::uint8_t> d) {
#ifdef _WIN32
    util::Sha256 out;
    if (d.size() < 1u << 31 && BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(d.data()), static_cast<ULONG>(d.size()), out.data(), static_cast<ULONG>(out.size())) == 0) return util::hex(out);
#endif
    return util::hex(util::sha256(d));
}
}

std::uint32_t Index::done() const { std::uint32_t n = 0; for (const auto &b : blocks) n += b.count; return n; }
std::uint64_t Index::bytes() const { std::uint64_t n = 0; for (const auto &b : blocks) n += b.bytes; return n; }
const Block *Index::at(std::uint32_t p) const {
    const auto it = std::upper_bound(blocks.begin(), blocks.end(), p, [](std::uint32_t v, const Block &b) { return v < b.first; });
    return it != blocks.begin() && p - (it - 1)->first < (it - 1)->count ? &*(it - 1) : nullptr;
}

std::string Index::text() const {
    std::ostringstream o;
    o << "zing " << version << "\njuego " << kEdition << "\ncinematica " << movie << "\norigen " << source << "\nimagenes " << pictures << "\ntamano " << width << ' ' << height << "\ncadencia " << fps << "\nmodelo " << model << '\n';
    for (const auto &b : blocks) o << "bloque " << b.first << ' ' << b.count << ' ' << b.bytes << ' ' << b.sha << '\n';
    o << "fin\n";
    return o.str();
}

std::vector<Index> parse_indexes(const std::string &text) {
    std::vector<Index> all;
    std::istringstream in(text);
    std::string line, word;
    Index now;
    bool open = false, pal = false;
    const auto bad = [] { throw std::runtime_error("indice de cinematicas danado"); };
    while (std::getline(in, line)) {
        std::istringstream l(line);
        if (!(l >> word)) continue;
        if (word == "zing") { if (open) bad(); now = {}, open = true, pal = false; if (!(l >> now.version)) bad(); if (now.version != kVersion) throw std::runtime_error("cinematicas hechas con otra version de ZING: " + now.version); }
        else if (!open) bad();
        else if (word == "juego") { if (!(l >> word) || word != kEdition) throw std::runtime_error("no es de la edicion PAL " + std::string(kEdition)); pal = true; }
        else if (word == "cinematica") { if (!(l >> now.movie) || !safe_name(now.movie)) bad(); }
        else if (word == "origen") { if (!(l >> now.source) || !hash_text(now.source)) bad(); }
        else if (word == "imagenes") { if (!(l >> now.pictures) || !now.pictures || now.pictures > 1'000'000) bad(); }
        else if (word == "tamano") { if (!(l >> now.width >> now.height)) bad(); }
        else if (word == "cadencia") { if (!(l >> now.fps) || (now.fps != 25 && now.fps != 60)) bad(); }
        else if (word == "modelo") { if (!(l >> now.model) || now.model.size() > 128) bad(); }
        else if (word == "bloque") {
            Block b;
            if (!(l >> b.first >> b.count >> b.bytes >> b.sha) || !hash_text(b.sha) || !b.count || b.count > 1000 || !b.bytes || b.bytes > kMostBlock) bad();
            if (b.first >= now.pictures || b.count > now.pictures - b.first || (!now.blocks.empty() && b.first < now.blocks.back().first + now.blocks.back().count)) bad();
            now.blocks.push_back(std::move(b));
        } else if (word == "fin") {
            if (!pal || now.movie.empty() || now.source.empty() || now.model.empty() || !now.pictures) bad();
            if (std::find(std::begin(kHeights), std::end(kHeights), now.height) == std::end(kHeights) || now.width != width_for(now.movie, now.height)) bad();
            all.push_back(std::move(now)), open = false;
        } else bad();
    }
    if (open) bad();
    return all;
}

std::string source_hash(const fs::path &iso, const Movie &movie) {
    util::Bytes d(static_cast<std::size_t>(movie.bytes));
    std::ifstream f(iso, std::ios::binary);
    f.seekg(static_cast<std::streamoff>(movie.sector) * 2048);
    if (!f.read(reinterpret_cast<char *>(d.data()), static_cast<std::streamsize>(d.size()))) throw std::runtime_error("no se puede leer el disco del juego");
    return hash_of(d);
}

int width_for(const std::string &movie, int height) { return movie.ends_with("_W") ? height * 16 / 9 : height * 4 / 3; }

fs::path Store::folder(const std::string &movie, int height, int fps) const {
    std::string flat = movie;
    std::replace(flat.begin(), flat.end(), '/', '-');
    return root_ / (std::to_string(height) + (fps == 60 ? "p60" : "p")) / flat;
}
fs::path Store::file(const Index &i, const Block &b) const {
    char name[16];
    std::snprintf(name, sizeof name, "%06u.mp4", b.first);
    return folder(i.movie, i.height, i.fps) / name;
}

std::optional<Index> Store::load(const std::string &movie, int height, int fps) const {
    try {
        const auto d = util::read_file(folder(movie, height, fps) / "indice.txt", kMostText);
        auto all = parse_indexes(std::string(d.begin(), d.end()));
        if (all.size() == 1 && all[0].movie == movie && all[0].height == height && all[0].fps == fps) return std::move(all[0]);
    } catch (const std::exception &) {}
    return std::nullopt;
}

std::vector<Index> Store::all() const {
    std::vector<Index> out;
    for (const int h : kHeights) for (const int fps : {25, 60}) {
        std::error_code ec;
        for (fs::directory_iterator it(root_ / (std::to_string(h) + (fps == 60 ? "p60" : "p")), ec), end; !ec && it != end; it.increment(ec)) try {
                const auto d = util::read_file(it->path() / "indice.txt", kMostText);
                for (auto &i : parse_indexes(std::string(d.begin(), d.end())))
                    if (i.height == h && i.fps == fps && folder(i.movie, h, fps) == it->path()) out.push_back(std::move(i));
            } catch (const std::exception &) {}
    }
    return out;
}

void Store::save(const Index &index) const {
    const std::string t = index.text();
    util::write_atomic(folder(index.movie, index.height, index.fps) / "indice.txt", {reinterpret_cast<const std::uint8_t *>(t.data()), t.size()}, util::Overwrite::yes);
}

void Store::add(Index &index, std::uint32_t first, std::uint32_t count, std::span<const std::uint8_t> data) {
    Block b{first, count, data.size(), hash_of(data)};
    fs::create_directories(folder(index.movie, index.height, index.fps));
    util::write_atomic(file(index, b), data, util::Overwrite::yes);
    index.blocks.insert(std::upper_bound(index.blocks.begin(), index.blocks.end(), first, [](std::uint32_t v, const Block &x) { return v < x.first; }), std::move(b));
    save(index);
}

util::Bytes Store::read(const Index &index, const Block &block) const {
    auto d = util::read_file(file(index, block), kMostBlock);
    if (d.size() != block.bytes || hash_of(d) != block.sha) throw std::runtime_error("bloque danado: " + util::to_utf8(file(index, block)));
    return d;
}

std::vector<std::uint32_t> Store::verify(Index &index, bool drop) {
    std::vector<std::uint32_t> wrong;
    for (const auto &b : index.blocks) try { read(index, b); } catch (const std::exception &) { wrong.push_back(b.first); }
    if (drop && !wrong.empty()) {
        std::erase_if(index.blocks, [&](const Block &b) { return std::find(wrong.begin(), wrong.end(), b.first) != wrong.end(); });
        save(index);
    }
    return wrong;
}

std::uint64_t Store::bytes() const {
    std::uint64_t n = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root_, ec), end; !ec && it != end; it.increment(ec))
        if (std::error_code e; it->is_regular_file(e)) if (const auto size = it->file_size(e); !e) n += size;
    return n;
}

void Store::clean_partial() const {
    std::error_code ec;
    fs::remove_all(root_ / "parcial", ec);
}

PackReport Store::export_pack(const fs::path &to, const std::vector<Index> &what, const Progress &progress) const {
    PackReport r;
    std::string text;
    std::uint64_t total = 0;
    for (const auto &i : what) text += i.text(), total += i.bytes();
    if (!total) throw std::runtime_error("no hay cinematicas restauradas que exportar");
    if (fs::exists(to)) throw std::runtime_error("ya existe " + util::to_utf8(to));
    fs::path part = to;
    part += ".parcial";
    try {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        const std::uint64_t size = text.size();
        const std::string mark = hash_of({reinterpret_cast<const std::uint8_t *>(text.data()), text.size()});
        out.write(kMagic, sizeof kMagic), out.write(reinterpret_cast<const char *>(&size), sizeof size), out << text << mark;
        for (const auto &i : what)
            for (const auto &b : i.blocks) {
                const auto d = read(i, b);  // de paso se comprueba: un paquete nunca sale con un bloque malo
                if (!out.write(reinterpret_cast<const char *>(d.data()), static_cast<std::streamsize>(d.size()))) throw std::runtime_error("no se puede escribir el paquete: ¿queda espacio?");
                ++r.added, r.bytes += d.size();
                if (progress && !progress(i.movie, r.bytes, total)) { r.cancelled = true; break; }
            }
        out.close();
        if (!out) throw std::runtime_error("no se puede escribir el paquete: ¿queda espacio?");
    } catch (...) {
        std::error_code ec;
        fs::remove(part, ec);
        throw;
    }
    if (r.cancelled) fs::remove(part);
    else fs::rename(part, to);
    return r;
}

PackReport Store::import_pack(const fs::path &from, const fs::path &iso, const Movies &movies, std::uint64_t most, const Progress &progress) {
    PackReport r;
    std::ifstream in(from, std::ios::binary);
    char magic[8];
    std::uint64_t size = 0;
    if (!in.read(magic, 8) || std::memcmp(magic, kMagic, 8) || !in.read(reinterpret_cast<char *>(&size), 8) || !size || size > kMostText) throw std::runtime_error("no es un paquete de ZING");
    std::string text(static_cast<std::size_t>(size), 0), mark(64, 0);
    if (!in.read(text.data(), static_cast<std::streamsize>(size)) || !in.read(mark.data(), 64) || mark != hash_of({reinterpret_cast<const std::uint8_t *>(text.data()), text.size()})) throw std::runtime_error("el manifiesto del paquete esta danado");
    const auto pack = parse_indexes(text);
    std::uint64_t total = 0, seen = 0, used = bytes(), offset = 16 + size + 64;
    for (const auto &i : pack) total += i.bytes();
    if (std::error_code ec; fs::file_size(from, ec) != offset + total) r.notes.push_back("el paquete esta incompleto: se importa lo que se pueda");
    std::vector<std::string> done;
    for (const auto &i : pack) {
        const std::uint64_t base = offset;
        offset += i.bytes();
        const auto skip = [&](const std::string &why) { r.notes.push_back(i.movie + " " + std::to_string(i.height) + (i.fps == 60 ? "p60: " : "p: ") + why), r.skipped += static_cast<std::uint32_t>(i.blocks.size()), seen += i.bytes(); };
        const Movie *m = movies.find(i.movie);
        if (!m || source_hash(iso, *m) != i.source) { skip("no corresponde a tu disco"); continue; }
        Index mine = load(i.movie, i.height, i.fps).value_or(Index{});
        const bool same = mine.source == i.source && mine.model == i.model && mine.pictures == i.pictures;
        if (!same && !mine.blocks.empty() && mine.done() >= i.done()) { skip("ya tienes otra version igual de completa"); continue; }
        if (!same) mine = i, mine.blocks.clear();  // nunca se mezclan dos modelos en una cinemática
        std::uint64_t at = base;
        for (const auto &b : i.blocks) {
            const std::uint64_t here = at;
            at += b.bytes, seen += b.bytes;
            if (const Block *old = mine.at(b.first)) {
                bool good = old->first == b.first && old->count == b.count;
                if (good) try { read(mine, *old); } catch (const std::exception &) { good = false; }
                if (good) { ++r.present; continue; }
                std::erase_if(mine.blocks, [&](const Block &x) { return x.first < b.first + b.count && b.first < x.first + x.count; });
            }
            if (used + b.bytes > most) throw std::runtime_error("la importacion pasaria del limite de espacio; lo ya importado se conserva");
            util::Bytes d(static_cast<std::size_t>(b.bytes));
            in.clear(), in.seekg(static_cast<std::streamoff>(here));
            if (!in.read(reinterpret_cast<char *>(d.data()), static_cast<std::streamsize>(d.size())) || hash_of(d) != b.sha) { ++r.skipped, r.notes.push_back(i.movie + ": bloque " + std::to_string(b.first) + " danado, no se importa"); continue; }
            add(mine, b.first, b.count, d);
            ++r.added, r.bytes += b.bytes, used += b.bytes;
            if (progress && !progress(i.movie, seen, total)) return r.cancelled = true, r;
        }
    }
    return r;
}

}
