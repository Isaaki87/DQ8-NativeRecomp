// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "util/lock.hpp"

#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace alchemy::util {

ProfileLock::ProfileLock(const std::filesystem::path &dir) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const auto path = dir / "en-uso.lock";
#ifdef _WIN32
    handle_ = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (handle_ == INVALID_HANDLE_VALUE) throw std::runtime_error("otro proceso esta usando este perfil");
#else
    handle_ = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (handle_ < 0 || ::flock(handle_, LOCK_EX | LOCK_NB) != 0) {
        if (handle_ >= 0) ::close(handle_);
        throw std::runtime_error("otro proceso esta usando este perfil");
    }
#endif
}

#ifdef _WIN32
ProfileLock::~ProfileLock() { CloseHandle(handle_); }
#else
ProfileLock::~ProfileLock() { ::close(handle_); }
#endif

}
