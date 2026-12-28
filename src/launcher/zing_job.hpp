// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// alchemy_zing en segundo plano, con lo que va diciendo. Un encargo a la vez; cortarlo conserva lo hecho.
#pragma once
#include "launcher/process.hpp"

#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace alchemy::launcher {

class ZingJob {
public:
    enum class Kind { none, status, make, pack_out, pack_in };
    struct State {
        Kind kind = Kind::none;
        bool running = false, ok = false, cancelled = false;
        double part = -1;
        std::string left;                   // lo que queda (H:MM:SS)
        std::string state;                  // de Status::state; vacío o «generando», trabajando
        std::uint64_t total = 0, missing = 0;
        double more_gb = 0, used_gb = 0;    // del estado
        std::string error;
        unsigned change = 0;
    };
    ~ZingJob() { stop(); }
    void start(Kind kind, std::vector<std::string> args, const std::filesystem::path &exe, const std::filesystem::path &folder);
    void cancel() { cancel_ = true; }
    void stop();
    State state() const { std::lock_guard g(lock_); return state_; }

private:
    void line(const std::string &l);
    mutable std::mutex lock_;
    State state_;
    std::atomic<bool> cancel_{false};
    std::thread thread_;
};

}
