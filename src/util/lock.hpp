// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Un perfil, un proceso: dos sesiones con la misma tarjeta se pisarían las partidas. El sistema libera el cerrojo
// aunque el proceso muera.
#pragma once
#include <filesystem>

namespace alchemy::util {

class ProfileLock {
public:
    explicit ProfileLock(const std::filesystem::path &profile_dir);  // lanza si otro proceso lo tiene
    ~ProfileLock();
    ProfileLock(const ProfileLock &) = delete;
    ProfileLock &operator=(const ProfileLock &) = delete;

private:
#ifdef _WIN32
    void *handle_;
#else
    int handle_;
#endif
};

}
