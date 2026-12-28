// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "util/files.hpp"

#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace alchemy::util {
namespace {

#ifdef _WIN32
std::error_code last_error() { return {static_cast<int>(GetLastError()), std::system_category()}; }

std::error_code write_through(const std::filesystem::path &path, std::span<const std::uint8_t> data) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return last_error();
    std::error_code ec;
    while (!data.empty() && !ec) {
        DWORD done = 0;
        if (!WriteFile(file, data.data(), static_cast<DWORD>(std::min<std::size_t>(data.size(), 1u << 20)), &done, nullptr)) ec = last_error();
        else if (!done) ec = std::make_error_code(std::errc::io_error);
        data = data.subspan(done);
    }
    if (!ec && !FlushFileBuffers(file)) ec = last_error();
    if (!CloseHandle(file) && !ec) ec = last_error();
    return ec;
}

std::error_code replace(const std::filesystem::path &from, const std::filesystem::path &to) {
    // Un antivirus o un indexador puede tener abierto el destino un instante.
    for (int attempt = 0;; ++attempt) {
        if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return {};
        const auto ec = last_error();
        if (attempt == 5 || (ec.value() != ERROR_SHARING_VIOLATION && ec.value() != ERROR_ACCESS_DENIED)) return ec;
        Sleep(10u << attempt);
    }
}
#else
std::error_code last_error() { return {errno, std::generic_category()}; }

std::error_code sync_path(const std::filesystem::path &path, int flags) {
    const int fd = ::open(path.c_str(), flags | O_CLOEXEC);
    if (fd < 0) return last_error();
    std::error_code ec;
    if (::fsync(fd) != 0) ec = last_error();
    ::close(fd);
    return ec;
}

std::error_code write_through(const std::filesystem::path &path, std::span<const std::uint8_t> data) {
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return last_error();
    std::error_code ec;
    while (!data.empty() && !ec) {
        const auto done = ::write(fd, data.data(), data.size());
        if (done < 0) {
            if (errno == EINTR) continue;
            ec = last_error();
        } else data = data.subspan(static_cast<std::size_t>(done));
    }
    if (!ec && ::fsync(fd) != 0) ec = last_error();
    if (::close(fd) != 0 && !ec) ec = last_error();
    return ec;
}

std::error_code replace(const std::filesystem::path &from, const std::filesystem::path &to) {
    if (::rename(from.c_str(), to.c_str()) != 0) return last_error();
    return sync_path(to.has_parent_path() ? to.parent_path() : ".", O_RDONLY | O_DIRECTORY);
}
#endif

}

void write_atomic(const std::filesystem::path &path, std::span<const std::uint8_t> data, Overwrite overwrite) {
    std::error_code ec;
    if (overwrite == Overwrite::no && std::filesystem::exists(path, ec)) throw std::runtime_error(to_utf8(path) + " ya existe y no se sobrescribe");
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    std::filesystem::path part = path;
    part += ".part";
    ec = write_through(part, data);
    if (!ec) ec = replace(part, path);
    if (ec) {
        std::error_code ignored;
        if (std::filesystem::is_regular_file(part, ignored)) std::filesystem::remove(part, ignored);  // lo que no es nuestro no se borra
        throw std::runtime_error("no se puede escribir " + to_utf8(path) + ": " + ec.message());
    }
}

}
