// SPDX-License-Identifier: Apache-2.0
// Runs a program and waits for it: the shader helper (COREGS_HW_SHADER_HELPER).
#pragma once
#include <atomic>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace irongs::platform {
struct HelperRun {
    bool started = false;
    bool finished = false;  // false with started: stopped here (cancelled or over time)
    long long code = -1;    // its exit code; a crash is the exception code on Windows, 128 + the signal elsewhere
};
// `program` with `arguments`, this process's environment and `extra` over it, no window. Ends with this process where the system can.
HelperRun RunHelper(const std::filesystem::path &program, const std::vector<std::string> &arguments,
                    const std::vector<std::pair<std::string, std::string>> &extra, const std::atomic<bool> &cancel, unsigned timeoutMs);
}  // namespace irongs::platform
