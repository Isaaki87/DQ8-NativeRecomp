// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Programas auxiliares sin ventana: su salida, línea a línea, y todos sus hijos se cierran con ellos.
#pragma once
#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace alchemy::launcher {

struct Command {
    std::filesystem::path program;
    std::vector<std::string> args;
    std::filesystem::path folder;
    std::vector<std::filesystem::path> path;  // delante del PATH
    bool low_priority = true;
};
// Espera a que termine y devuelve su código; -1 si no arranca o si `cancel` lo corta. Las barras de avance con \r cuentan como líneas.
int run_process(const Command &c, const std::function<void(const std::string &)> &line, const std::atomic<bool> &cancel);
// Arranca y no espera.
bool launch_process(const std::filesystem::path &program, const std::vector<std::string> &args, const std::filesystem::path &folder);
// RecompLauncher u otro programa que instala y actualiza el juego (docs/RECOMPLAUNCHER.md): lo dice con RECOMPLAUNCHER=1.
bool managed();
// La carpeta de datos que da ese programa, RECOMPLAUNCHER_DATA; sin él, `otherwise`.
std::filesystem::path data_folder(const std::filesystem::path &otherwise);

}
