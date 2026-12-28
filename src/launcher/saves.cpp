// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launcher/saves.hpp"
#include "launch/dq8_pal.hpp"
#include "launcher/canvas.hpp"
#include "launcher/config_file.hpp"
#include "memcard/memcard.hpp"
#include "whack/ledger.hpp"

#include <algorithm>
#include <chrono>

namespace alchemy::launcher {
namespace fs = std::filesystem;
namespace {
std::int64_t seconds_of(fs::file_time_type t) { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::clock_cast<std::chrono::system_clock>(t).time_since_epoch()).count(); }

// La consola fecha en hora de Japón, y el juego no pasa de día al sumar las nueve horas.
std::int64_t when(const memcard::Stamp &s) {
    using namespace std::chrono;
    const year_month_day d{year(s[6] | s[7] << 8), month(s[5]), day(s[4])};
    if (!d.ok()) return 0;
    return duration_cast<seconds>(sys_days(d).time_since_epoch()).count() + (s[3] + 15) % 24 * 3600 + s[2] * 60 + s[1];
}
}

std::vector<SaveEntry> Saves::read(const save::Identity &here) {
    std::vector<SaveEntry> out;
    std::error_code ec;
    save::CardPrint print;
    const whack::Ledger ledger(dir_);
    if (const auto file = dir_ / "tarjeta.ps2"; fs::exists(file, ec)) try {
        const auto card = memcard::Card::open(file);
        print = save::print_card(&card.image());
        const auto prints = whack::read_logs(card.image());
        for (const auto &s : card.saves()) {
            const auto log = memcard::dq8_log(s.name);
            if (!log) continue;
            SaveEntry e;
            e.church = true, e.log = *log + 1;
            const auto save = card.extract(s.name);
            for (const auto &f : save.files) if (f.name == s.name) {
                e.when = when(f.modified);
                if (const auto i = launch::dq8_pal::read_log(f.data)) e.hero = i->hero, e.level = i->level, e.seconds = i->fields / 50, e.wide = i->wide;
                else e.refusal = SaveEntry::Refusal::damaged;
            }
            if (const auto p = prints.find(e.log); p != prints.end()) e.modified = ledger.log_marked(p->second);
            out.push_back(std::move(e));
        }
    } catch (const std::exception &e) { std::fprintf(stderr, "[partidas] %s\n", e.what()); }
    const save::Slots slots(dir_);
    for (const auto &slot : slots.list()) {
        SaveEntry e;
        e.slot = slot;
        const auto file = slots.path(slot);
        auto &h = headers_[slot];
        const auto time = fs::last_write_time(file, ec);
        const auto bytes = fs::file_size(file, ec);
        if (h.time != time || h.bytes != bytes) {
            h = {time, bytes, {}};
            try {
                std::ifstream in(file, std::ios::binary);
                util::Bytes head(static_cast<std::size_t>(std::min<std::uintmax_t>(bytes, 64u << 10)));
                in.read(reinterpret_cast<char *>(head.data()), static_cast<std::streamsize>(head.size()));
                h.info = save::inspect(head, bytes);
            } catch (const std::exception &) {}
        }
        e.when = h.info ? h.info->saved_at : seconds_of(time);
        if (!h.info) e.refusal = SaveEntry::Refusal::damaged;
        else if (save::refuse_reason(*h.info, here, h.info->card)) e.refusal = SaveEntry::Refusal::version;
        else if (save::refuse_reason(*h.info, here, print)) e.refusal = SaveEntry::Refusal::later;
        if (h.info) e.modified = ledger.state_marked(std::to_string(h.info->saved_at) + "-" + std::to_string(h.info->vblank));
        const auto card = read_values(fs::path(file).replace_extension(".ficha"));
        const auto get = [&](const char *k) { const auto i = card.find(k); return i == card.end() ? std::string() : i->second; };
        if (get("fecha") == std::to_string(e.when)) {  // la ficha es la de este estado y no la de uno sustituido
            e.hero = get("heroe"), e.level = std::atoi(get("nivel").c_str()), e.seconds = std::atoll(get("segundos").c_str()), e.wide = get("ancho") == "1";
            if (const auto p = fs::path(file).replace_extension(".jpg"); fs::exists(p, ec)) e.picture = p;
        }
        out.push_back(std::move(e));
    }
    std::stable_sort(out.begin(), out.end(), [](const auto &a, const auto &b) { return a.when > b.when; });
    return out;
}

void Saves::describe(const std::string &slot, std::int64_t when_, const session::Game &g) const {
    const auto file = save::Slots(dir_).path(slot);
    std::error_code ec;
    const auto picture = fs::path(file).replace_extension(".jpg");
    fs::remove(picture, ec);
    if (g.width > 0) {
        auto pixels = g.picture;
        for (auto &p : pixels) p |= 0xFF000000u;
        (void)Canvas::encode(picture, pixels.data(), g.width, g.height, g.wide ? 384 : 288, 216);
    }
    try {
        write_values(fs::path(file).replace_extension(".ficha"), {{"fecha", std::to_string(when_)}, {"heroe", g.hero}, {"nivel", std::to_string(g.level)}, {"segundos", std::to_string(g.seconds)}, {"ancho", g.wide ? "1" : "0"}}, "Lo que el menu ensena de esta partida; no hace falta para cargarla");
    } catch (const std::exception &e) { std::fprintf(stderr, "[partidas] %s\n", e.what()); }
}

std::string Saves::free_slot() const {
    const save::Slots slots(dir_);
    for (int i = 1; i < 100; ++i) if (!slots.exists(std::to_string(i))) return std::to_string(i);
    return {};
}

}
