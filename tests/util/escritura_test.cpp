// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Mata 40 veces, en momentos distintos, a un proceso que reescribe sin parar un fichero del tamaño de una tarjeta. El fichero
// debe quedar siempre entero, con una versión o con otra. Un corte de corriente no se puede probar aquí: para eso se fuerza
// el disco antes y después de renombrar.
// --inyectar escribe encima, sin fichero aparte: la prueba tiene que notarlo.
#include "util/files.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace alchemy;

namespace {
constexpr std::size_t kSize = 8'650'752;

void write_forever(const std::filesystem::path &path, bool careless) {
    for (std::uint8_t n = 1;; n = n == 255 ? 1 : n + 1) {
        const util::Bytes data(kSize, n);
        if (careless) std::ofstream(path, std::ios::binary | std::ios::trunc).write(reinterpret_cast<const char *>(data.data()), kSize);
        else util::write_atomic(path, data, util::Overwrite::yes);
    }
}

bool whole(const std::filesystem::path &path) {
    const auto data = util::read_file(path, 1u << 24);
    if (data.size() != kSize || !data[0]) return false;
    for (const auto b : data)
        if (b != data[0]) return false;
    return true;
}

void run_and_kill(const char *self, const std::string &path, bool careless, int ms) {
#ifdef _WIN32
    std::string line = "\"" + std::string(self) + "\" --hijo \"" + path + "\"" + (careless ? " --inyectar" : "");
    STARTUPINFOA si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) std::exit(3);
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    TerminateProcess(pi.hProcess, 9);
    WaitForSingleObject(pi.hProcess, INFINITE);
    CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
#else
    (void)self;
    const pid_t child = ::fork();
    if (!child) write_forever(path, careless);
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    ::kill(child, SIGKILL);
    ::waitpid(child, nullptr, 0);
#endif
}
}

int main(int argc, char **argv) try {
    if (argc >= 3 && std::string(argv[1]) == "--hijo") write_forever(argv[2], argc > 3);
    if (argc < 2) return 2;
    const bool careless = argc > 2;
    const std::filesystem::path dir = argv[1];
    std::filesystem::create_directories(dir);
    const auto file = dir / "tarjeta.bin";
    util::write_atomic(file, util::Bytes(kSize, 1), util::Overwrite::yes);
    int broken = 0, changed = 0;
    std::uint8_t last = 1;
    int cuts = 0;
    // Con el defecto inyectado, una tanda de 40 daña una o dos veces y a veces ninguna: se insiste hasta verlo.
    for (int i = 0; i < 40 || (careless && !broken && i < 400); ++i, ++cuts) {
        run_and_kill(argv[0], file.string(), careless, 60 + i * 7 % 97);
        broken += !whole(file);
        const auto now = util::read_file(file, 1u << 24);
        if (!now.empty()) changed += now[0] != last, last = now[0];
    }
    // Un destino imposible debe avisar y no dejar restos.
    bool threw = false;
    std::filesystem::create_directories(dir / "ocupado");
    try { util::write_atomic(dir / "ocupado", util::Bytes(16, 1), util::Overwrite::yes); } catch (const std::exception &) { threw = true; }
    const bool clean = !std::filesystem::exists(dir / "ocupado.part");
    // Algo ajeno con el nombre del temporal: se avisa y no se borra.
    bool blocked = false;
    std::filesystem::create_directories(dir / "ajeno.part");
    try { util::write_atomic(dir / "ajeno", util::Bytes(16, 1), util::Overwrite::yes); } catch (const std::exception &) { blocked = true; }
    blocked &= std::filesystem::is_directory(dir / "ajeno.part");
    std::printf("cortes=%d danados=%d con_version_nueva=%d error_avisado=%d sin_restos=%d ajeno_intacto=%d\n", cuts, broken, changed, threw, clean, blocked);
    if (!changed) return std::fprintf(stderr, "el proceso nunca llego a escribir: la prueba no vale\n"), 1;
    return broken || !threw || !clean || !blocked ? 1 : 0;
} catch (const std::exception &e) {
    std::fprintf(stderr, "error: %s\n", e.what());
    return 1;
}
