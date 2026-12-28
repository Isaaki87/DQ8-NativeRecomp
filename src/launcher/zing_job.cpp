// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launcher/zing_job.hpp"

#include <cstdio>
#include <cstdlib>

namespace alchemy::launcher {
namespace {
// «clave=valor» dentro de una línea; el valor acaba en el espacio.
std::string field(const std::string &l, const char *key) {
    const std::string k = std::string(key) + "=";
    auto at = l.find(k);
    while (at != std::string::npos && at && l[at - 1] != ' ') at = l.find(k, at + 1);
    return at == std::string::npos ? "" : l.substr(at + k.size(), l.find(' ', at) - at - k.size());
}
}

void ZingJob::start(Kind kind, std::vector<std::string> args, const std::filesystem::path &exe, const std::filesystem::path &folder) {
    stop();
    cancel_ = false;
    {
        std::lock_guard g(lock_);
        const State old = state_;
        state_ = {}, state_.kind = kind, state_.running = true, state_.change = old.change + 1;
        state_.total = old.total, state_.missing = old.missing, state_.more_gb = old.more_gb, state_.used_gb = old.used_gb;
    }
    thread_ = std::thread([=, this] {
        const int code = run_process({exe, args, folder, {}, true}, [this](const std::string &l) { line(l); }, cancel_);
        std::lock_guard g(lock_);
        state_.running = false, state_.ok = code == 0, state_.cancelled = cancel_, ++state_.change;
        if (code < 0 && !cancel_ && state_.error.empty()) state_.error = "alchemy_zing.exe";
    });
}

void ZingJob::stop() {
    cancel_ = true;
    if (thread_.joinable()) thread_.join();
}

void ZingJob::line(const std::string &l) {
    std::lock_guard g(lock_);
    unsigned long long total = 0, missing = 0;
    int percent = 0;
    if (state_.kind == Kind::status && l.starts_with("encargo ")) {
        const auto at = l.find(": ");
        if (at != std::string::npos && std::sscanf(l.c_str() + at, ": %llu imagenes, faltan %llu, unos %lf GB mas; la carpeta ocupa %lf", &total, &missing, &state_.more_gb, &state_.used_gb) == 4) state_.total = total, state_.missing = missing;
    } else if (const auto p = field(l, "por_ciento"); !p.empty()) {
        state_.part = std::atof(p.c_str()) / 100, state_.left = field(l, "queda");
        state_.state = l.substr(0, l.find(" cinematica="));
    } else if (state_.kind != Kind::status && std::sscanf(l.c_str(), "%d %%", &percent) == 1) state_.part = percent / 100.0;
    else if (l.starts_with("ERROR: ")) state_.error = l.substr(7);
    else if (l.starts_with("resultado=parado")) state_.error = l.substr(10, l.find(" dispositivo") - 10);
}

}
