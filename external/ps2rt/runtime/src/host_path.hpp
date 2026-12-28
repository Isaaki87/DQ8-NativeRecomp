#pragma once

// DQ8 Native Recomp (2026-12-26): every path in the options is UTF-8. Windows reads a plain char path in its own code
// page, so "José" named another folder: the card there was taken for a missing one and a blank card was mounted.
#include <filesystem>
#include <string>

namespace ps2 {

inline std::filesystem::path host_path(const std::string &utf8) { return std::filesystem::path(std::u8string(utf8.begin(), utf8.end())); }

}
