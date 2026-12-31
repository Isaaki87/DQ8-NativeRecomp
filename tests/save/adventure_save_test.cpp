// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "save/adventure_save.hpp"
#include "ps2/state.hpp"
#include "save/lz4_block.hpp"

#include <cstdio>
#include <cstring>
#include <functional>
#include <random>

using namespace alchemy;
using save::Info;

static int g_failures = 0;
static void check(bool ok, const char *what) {
    if (!ok) std::printf("FALLO: %s\n", what), ++g_failures;
}
static bool throws(const std::function<void()> &f) {
    try { f(); } catch (const std::exception &) { return true; }
    return false;
}

int main(int argc, char **argv) {
    const bool negative = argc > 2 && !std::strcmp(argv[2], "--inyectar");
    if (argc < 2) return 2;
    const std::string abc = "abc";
    check(util::hex(util::sha256({reinterpret_cast<const std::uint8_t *>(abc.data()), 3})) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 de 'abc'");
    check(util::hex(util::sha256({})) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "SHA-256 vacio");

    std::mt19937 rng(8);
    for (std::size_t n : {0, 1, 4, 11, 12, 13, 14, 20, 64, 255, 300, 5000, 70000, 200000})
        for (int kind = 0; kind < 4; ++kind) {
            util::Bytes in(n);
            for (std::size_t i = 0; i < n; ++i) in[i] = static_cast<std::uint8_t>(kind == 0 ? 0 : kind == 1 ? rng() : kind == 2 ? i / 7 : rng() % 4 ? (i ? in[i - 1] : 0) : rng());
            const auto packed = save::lz4_compress(in);
            util::Bytes out(n, 0xCC);
            check(save::lz4_decompress(packed, out) && out == in, "LZ4 ida y vuelta");
            util::Bytes wrong(n + 1);
            check(!save::lz4_decompress(packed, wrong), "LZ4 con otro tamano");
            for (int k = 0; k < 50 && !packed.empty(); ++k) {  // datos dañados: puede fallar, nunca salirse
                auto bad = packed;
                bad[rng() % bad.size()] = static_cast<std::uint8_t>(rng());
                (void)save::lz4_decompress(bad, out);
            }
        }

    util::Bytes state(3u << 20 | 77);
    for (std::size_t i = 0; i < state.size(); ++i) state[i] = static_cast<std::uint8_t>(i < 1u << 20 ? rng() : i >> 9);
    const util::Bytes card(1000, 3), other(1000, 4);
    Info info;
    info.identity.runtime = "ps2rt-prueba", info.identity.state_version = 10, info.identity.elf[5] = 9;
    info.card = save::print_card(&card), info.vblank = 1234, info.console_clock = 1166400000, info.saved_at = 55, info.profile = "h\xC3\xA9roe";
    const auto file = save::pack(info, state);
    Info got;
    check(save::unpack(file, got) == state, "contenido integro");
    check(got.identity == info.identity && got.card == info.card && got.vblank == 1234 && got.console_clock == info.console_clock && got.saved_at == 55 && got.profile == info.profile, "cabecera integra");
    check(file.size() < state.size() / 2, "comprime");

    // Cualquier byte cambiado o cualquier corte se detecta antes de devolver nada.
    bool caught = true;
    for (int k = 0; k < 400; ++k) {
        auto bad = file;
        const std::size_t at = k < 200 ? static_cast<std::size_t>(k) : rng() % bad.size();
        bad[at] ^= static_cast<std::uint8_t>(1u << rng() % 8);
        caught = caught && throws([&] { (void)save::unpack(bad, got); });
    }
    check(caught, "detecta un bit cambiado");
    for (const std::size_t n : {std::size_t{0}, std::size_t{7}, std::size_t{100}, file.size() - 1})
        check(throws([&] { (void)save::unpack(std::span(file).first(n), got); }), "detecta un corte");
    auto longer = file;
    longer.push_back(0);
    check(throws([&] { (void)save::unpack(longer, got); }), "detecta datos sobrantes");

    const auto here = info.identity;
    check(!save::refuse_reason(info, here, info.card), "estado compatible");
    auto id = here;
    id.elf[0] ^= 1;
    check(save::refuse_reason(info, id, info.card).has_value(), "rechaza otro ELF");
    id = here, id.serial = "SLUS-21207";
    check(save::refuse_reason(info, id, info.card).has_value(), "rechaza otra edicion");
    id = here, ++id.state_version;
    check(save::refuse_reason(info, id, info.card).has_value(), "rechaza otra serializacion");
    id = here, id.runtime = "otro";
    check(save::refuse_reason(info, id, info.card).has_value(), "rechaza otro runtime");
    Info before = info;
    const std::string base = "ps2rt-prueba+ee-1", old = "+vu1-69d9de929a17b7e6", now = "+vu1-626668fd313cd93d";
    before.identity.runtime = base + old, id = here, id.runtime = base + now;
    check(!save::refuse_reason(before, id, info.card), "acepta la traduccion del VU1 anterior, que guarda lo mismo");
    before.identity.runtime = base + "+vu1-0000000000000000";
    check(save::refuse_reason(before, id, info.card).has_value(), "rechaza una traduccion del VU1 desconocida");
    before.identity.runtime = base + now, id.runtime = base + old;
    check(save::refuse_reason(before, id, info.card).has_value(), "no vale al reves");
    before.identity.runtime = "ps2rt-otro+ee-1" + old, id.runtime = base + now;
    check(save::refuse_reason(before, id, info.card).has_value(), "la equivalencia no tapa otro runtime");
    check(save::refuse_reason(info, here, save::print_card(negative ? &card : &other)).has_value(), "rechaza otra tarjeta");
    check(save::refuse_reason(info, here, save::print_card(nullptr)).has_value(), "rechaza si falta la tarjeta");

    const std::filesystem::path dir = util::from_utf8(argv[1]);
    std::error_code ec;
    for (const char *f : {"1.alcsave", "2.alcsave", "rapido.alcsave", "rapido.alcsave.anterior"}) std::filesystem::remove(dir / "estados" / f, ec);
    const save::Slots slots(dir);
    const util::Bytes a(10, 1), b(10, 2);
    slots.store("1", a, false);
    check(throws([&] { slots.store("1", b, false); }) && slots.read("1") == a, "una ranura numerada no se pisa sin permiso");
    slots.store("1", b, true);
    check(slots.read("1") == b, "con permiso si");
    slots.store("rapido", a, false), slots.store("rapido", b, false);
    check(slots.read("rapido") == b && util::read_file(dir / "estados" / "rapido.alcsave.anterior", 100) == a, "el rapido conserva el anterior");
    check(slots.list() == std::vector<std::string>{"1", "rapido"}, "lista de ranuras");
    for (const char *s : {"0", "100", "../x", "", "01", "a"}) check(throws([&] { (void)slots.path(s); }), "ranura invalida");
    {
        // El serializador del runtime no deja pasar el relleno de las estructuras: dos máquinas iguales, mismos bytes.
        struct Gap { std::uint8_t a; std::uint64_t b; std::uint16_t c; };
        struct Nest { std::uint8_t a; Gap in[2]; };
        struct Out : ps2::state::Stream {
            std::vector<std::uint8_t> all;
            Out() : Stream(true) {}
            void bytes(void *p, std::size_t n) override { all.insert(all.end(), static_cast<std::uint8_t *>(p), static_cast<std::uint8_t *>(p) + n); }
        };
        const auto dump = [](int garbage) {
            Gap one, two[2];
            Nest nest;
            std::memset(&nest, garbage, sizeof nest);
            nest.a = 7;
            for (Gap &g : nest.in) g.a = 8, g.b = 9, g.c = 10;
            std::memset(&one, garbage, sizeof one), std::memset(two, garbage, sizeof two);
            one.a = 1, one.b = 2, one.c = 3, two[0].a = two[1].a = 4, two[0].b = two[1].b = 5, two[0].c = two[1].c = 6;
            Out out;
            out.pod(one), out.pod(two), out.pod(nest);
            return out.all;
        };
        check(dump(0xAA) == dump(0x55) && dump(0).size() == 3 * sizeof(Gap) + sizeof(Nest), "el relleno no llega al estado");
    }
    std::printf("%s\n", g_failures ? "con fallos" : "ok");
    return g_failures ? 1 : 0;
}
