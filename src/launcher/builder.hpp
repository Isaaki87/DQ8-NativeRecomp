// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Alchemy Builder: traduce y compila la aventura en el equipo del usuario, solo con lo que trae el producto en kit/ (tools/kit/montar.py).
// No usa nada instalado, ni el PATH, ni variables de entorno.
#pragma once
#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace alchemy::launcher {

struct Places {
    std::filesystem::path root;       // la carpeta con temas/ y kit/
    std::filesystem::path adventure;  // lo que se prepara en este equipo
    std::filesystem::path exe;
    std::filesystem::path elf() const;     // el de la aventura preparada o, en desarrollo, el de generated/
    std::filesystem::path module() const { return adventure / "aventura.dll"; }
};
Places find_places();

class Builder {
public:
    enum class Step { check, extract, translate, compile, link, verify };
    static constexpr int kSteps = 6;
    enum class Failure { none, cancelled, kit, space, disc, translate, compile, replace, verify };
    struct State {
        bool running = false, done = false;
        Step step = Step::check;
        int made = 0, total = 0;       // ficheros; 0 de 0 en las fases que no se pueden contar
        Failure failure = Failure::none;
        std::string detail;            // lo último que ha dicho la herramienta que ha fallado
        double seconds = 0;
        unsigned change = 0;           // sube cuando la página tiene que rehacerse
    };
    ~Builder();
    void start(const Places &places, const std::filesystem::path &iso, const std::filesystem::path &data);
    void cancel() { cancel_ = true; }
    State state() const;

private:
    void work(const Places &p, const std::filesystem::path &iso, const std::filesystem::path &data);
    void enter(Step s, int total = 0);
    void advance();
    mutable std::mutex lock_;
    State state_;
    std::chrono::steady_clock::time_point began_;
    std::atomic<bool> cancel_{false};
    std::thread thread_;
};

}
