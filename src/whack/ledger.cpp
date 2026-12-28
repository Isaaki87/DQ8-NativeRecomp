// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "whack/ledger.hpp"
#include "memcard/memcard.hpp"
#include "util/files.hpp"
#include "util/sha256.hpp"

#include <sstream>

namespace alchemy::whack {

Logs read_logs(std::span<const std::uint8_t> image) {
    Logs out;
    const auto card = memcard::Card::parse(image);
    for (const auto &info : card.saves()) {
        const auto log = memcard::dq8_log(info.name);
        if (!log) continue;
        util::Bytes all;
        for (const auto &f : card.extract(info.name).files) {
            all.insert(all.end(), f.name.begin(), f.name.end()), all.push_back(0);
            all.insert(all.end(), f.data.begin(), f.data.end());
        }
        out[*log + 1] = util::hex(util::sha256(all));
    }
    return out;
}

Ledger::Ledger(const std::filesystem::path &profile_dir) : file_(profile_dir / "whack" / "marcas.txt") {
    std::error_code ec;
    if (!std::filesystem::exists(file_, ec)) return;
    const auto data = util::read_file(file_, 4u << 20);
    std::istringstream in(std::string(data.begin(), data.end()));
    for (std::string line; std::getline(in, line);)
        if (line.starts_with("diario ") || line.starts_with("estado ")) marks_.insert(line);
}

std::vector<int> Ledger::marked(const Logs &logs) const {
    std::vector<int> out;
    for (const auto &[log, print] : logs)
        if (log_marked(print)) out.push_back(log);
    return out;
}

void Ledger::saving(const Logs &before, const Logs &after, bool modified) {
    const auto old = marks_;
    for (const auto &[log, print] : after) {
        const auto it = before.find(log);
        if (it != before.end() && it->second == print) continue;
        if (modified) marks_.insert("diario " + print);
        else marks_.erase("diario " + print);
    }
    if (marks_ != old) write();
}

void Ledger::state(const std::string &id) {
    if (marks_.insert("estado " + id).second) write();
}

void Ledger::write() const {
    std::filesystem::create_directories(file_.parent_path());
    std::string s = "WHACK: partidas modificadas de este perfil (docs/WHACK.md)\n";
    for (const auto &m : marks_) s += m + "\n";
    util::write_atomic(file_, {reinterpret_cast<const std::uint8_t *>(s.data()), s.size()}, util::Overwrite::yes);
}

}
