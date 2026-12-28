// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Con un argumento contrasta además una tarjeta formateada y escrita por el propio juego (no se versiona).
#include "memcard/memcard.hpp"
#include "util/files.hpp"

#include <cstdio>
#include <cstring>
#include <functional>

using namespace alchemy::memcard;

static int g_failures = 0;
static void check(bool ok, const char *what) {
    if (!ok) std::printf("FALLO: %s\n", what), ++g_failures;
}
static bool throws(const std::function<void()> &f) {
    try { f(); } catch (const std::exception &) { return true; }
    return false;
}
static Save sample(int log, std::size_t bytes, std::uint8_t seed) {
    Save s;
    s.name = dq8_save_name(log);
    s.created = {0, 1, 2, 3, 4, 5, 6, 7}, s.modified = {0, 9, 8, 7, 6, 5, 6, 7};
    for (const auto &[name, size] : {std::pair<std::string, std::size_t>{"icon.sys", 964}, {"dq8ic.ico", 0}, {s.name, bytes}}) {
        File f{name, 0x8497, s.created, s.modified, std::vector<std::uint8_t>(size)};
        for (std::size_t i = 0; i < size; ++i) f.data[i] = static_cast<std::uint8_t>(i * 31 + seed);
        s.files.push_back(std::move(f));
    }
    return s;
}
static bool same(const Save &a, const Save &b) {
    if (a.name != b.name || a.mode != b.mode || a.created != b.created || a.modified != b.modified || a.files.size() != b.files.size()) return false;
    for (std::size_t i = 0; i < a.files.size(); ++i)
        if (a.files[i].name != b.files[i].name || a.files[i].data != b.files[i].data || a.files[i].modified != b.files[i].modified || a.files[i].mode != b.files[i].mode) return false;
    return true;
}

int main(int argc, char **argv) {
    const bool negative = argc > 1 && !std::strcmp(argv[1], "--control-negativo");
    Card c = Card::formatted();
    check(c.bad_ecc_pages() == 0, "ECC de la tarjeta nueva");
    check(c.saves().empty() && c.free_bytes() == 8134u * 1024, "tarjeta nueva vacia");
    const auto empty = c.image();

    const Save one = sample(0, 23776, 1), two = sample(29, 1024 * 3, 2);
    c.insert(one), c.insert(two);
    Card back = Card::parse(c.image());
    check(back.saves().size() == 2 && same(back.extract(one.name), one) && same(back.extract(two.name), two), "ida y vuelta de dos partidas");
    check(back.bad_ecc_pages() == 0, "ECC tras escribir");

    const auto before = c.image();
    check(throws([&] { c.insert(sample(0, 10, 9)); }) && c.image() == before, "no sobrescribe sin permiso");
    const std::uint64_t free = c.free_bytes();
    c.insert(sample(0, 23776, 7), true);
    check(c.free_bytes() == free && same(c.extract(one.name), sample(0, 23776, 7)) && same(c.extract(two.name), two), "sustituir libera lo viejo y respeta lo demas");
    const auto full = c.image();
    check(throws([&] { c.insert(sample(5, 8u << 20, 3)); }) && c.image() == full, "si no cabe, la tarjeta no cambia");

    // Muchas partidas: el directorio raíz crece más allá de su primer cluster.
    Card many = Card::formatted();
    for (int i = 0; i < kDq8Logs; ++i) many.insert(sample(i, 5000 + i, static_cast<std::uint8_t>(i)));
    bool all = many.saves().size() == kDq8Logs;
    for (int i = 0; i < kDq8Logs; ++i) all = all && same(many.extract(dq8_save_name(i)), sample(i, 5000 + i, static_cast<std::uint8_t>(i)));
    check(all, "los 30 diarios");

    const auto psu = to_psu(one);
    check(psu.size() == 512 * 6 + 1024 + 24576 && same(from_psu(psu), one), ".psu ida y vuelta");
    for (const std::size_t cut : {std::size_t{0}, std::size_t{600}, psu.size() / 2})
        check(throws([&] { (void)from_psu(std::span(psu).first(cut)); }), ".psu cortado");

    Save usa = one;
    usa.name = "BASLUS-21207dq8_0";
    check(throws([&] { require_dq8_pal(usa); }), "rechaza la edicion americana");
    Save hollow = one;
    hollow.files.pop_back();
    check(throws([&] { require_dq8_pal(hollow); }), "rechaza una partida incompleta");
    require_dq8_pal(one);
    check(dq8_log("BESLES-53974dq8_29") == 29 && !dq8_log("BESLES-53974dq8_30") && !dq8_log("BESLES-53974dq8_01") && !dq8_log("BESLES-53974dq8_"), "numero de diario");

    check(throws([&] { (void)Card::parse(std::vector<std::uint8_t>(kRawBytes, 0xFF)); }), "sin formato");
    check(throws([&] { (void)Card::parse(std::vector<std::uint8_t>(100)); }), "tamano");
    // Daños en la FAT y en el directorio: error, nunca un bucle ni un acceso fuera.
    for (std::size_t page = 0; page < 84; ++page)
        for (const std::uint8_t v : {std::uint8_t{0x00}, std::uint8_t{0x80}, std::uint8_t{0xFF}}) {
            auto bad = back.image();
            std::memset(bad.data() + page * kPageRaw, v, 64);
            try { (void)Card::parse(bad).saves(); } catch (const std::exception &) {}
        }

    if (argc > 1 && !negative) {
        const auto image = alchemy::util::read_file(argv[1], kRawBytes);
        const Card game = Card::parse(image);
        check(game.bad_ecc_pages() == 0, "ECC escrito por el juego");
        check(std::memcmp(image.data(), empty.data(), 0x152) == 0, "superbloque igual al del juego");
        std::size_t fat_same = 0;
        for (std::size_t p = 16; p < 82; ++p) fat_same += std::memcmp(image.data() + p * kPageRaw, empty.data() + p * kPageRaw, kPageRaw) == 0;
        Card rebuilt = Card::formatted();
        for (const auto &s : game.saves()) rebuilt.insert(game.extract(s.name));
        std::size_t content = 0, pages = 0;
        for (const auto &s : game.saves()) ++pages, content += same(rebuilt.extract(s.name), game.extract(s.name));
        check(content == pages && pages, "partida del juego copiada a una tarjeta propia");
        std::printf("tarjeta del juego: %zu partidas, %zu de 66 paginas de tablas iguales a las de una vacia\n", pages, fat_same);
    }
    if (negative) {
        auto bad = back.image();
        bad[kPageRaw * 100 + 5] ^= 1;
        check(Card::parse(bad).bad_ecc_pages() == 0, "control: un bit cambiado debe verse");
    }
    std::printf("%s\n", g_failures ? "con fallos" : "ok");
    return g_failures ? 1 : 0;
}
