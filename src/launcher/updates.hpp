// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Actualizaciones con el formato de GitHub Releases. El origen es configurable; el de fábrica, el repositorio oficial.
// No se envía nada del equipo, del disco ni del jugador.
#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace alchemy::launcher {

struct Release {
    std::string version, notes;      // «0.0.2», y el texto de la publicación
    std::string file, address;       // el paquete .zip
    std::string sha256;
    std::uint64_t bytes = 0;
    std::string module, runtime;     // de la línea «compatibilidad: modulo=… runtime=…» de las notas; vacío: no se sabe
};
// Lee la respuesta de /releases (se queda con la versión más alta, experimentales incluidas) o la de una sola publicación. Lanza si no hay ninguna
// con un paquete y su huella.
Release parse_release(std::string_view json);
// Negativo, cero o positivo. Una versión sin sufijo va después de la misma con él.
int compare_versions(std::string_view a, std::string_view b);

// Sustitución de los ficheros del programa, con vuelta atrás. Solo toca lo que trae el paquete y nunca lo del jugador.
bool belongs_to_player(const std::filesystem::path &name);
void apply_update(const std::filesystem::path &root, const std::filesystem::path &fresh, const std::filesystem::path &folder, const std::string &version);
// Al arrancar, antes que nada. Si una sustitución se quedó a medias, o la versión nueva no llegó a su menú la última vez, vuelve la anterior.
struct Settled { std::string fresh; bool restored = false; };  // versión recién puesta; restored: hay que abrir el programa repuesto
Settled settle_update(const std::filesystem::path &root, const std::filesystem::path &folder);
void confirm_update(const std::filesystem::path &folder);  // la versión nueva ha llegado al menú
bool can_restore(const std::filesystem::path &folder);
void restore_previous(const std::filesystem::path &root, const std::filesystem::path &folder);

class Updater {
public:
    enum class Step { idle, checking, none, found, downloading, checking_package, ready, failed };
    enum class Failure { none, network, answer, hash, package, space, cancelled };
    struct State {
        Step step = Step::idle;
        Failure failure = Failure::none;
        Release release;
        std::uint64_t got = 0;
        std::string detail;
        unsigned change = 0;
    };
    ~Updater();
    void check(const std::string &source, const std::string &current);
    void download(const std::filesystem::path &folder);  // solo tras el sí del jugador
    void cancel() { cancel_ = true; }
    State state() const { std::lock_guard g(lock_); return state_; }
    std::filesystem::path package() const { std::lock_guard g(lock_); return package_; }  // la carpeta ya comprobada
private:
    void run(std::function<void()> work);
    void set(Step s, Failure f = Failure::none, const std::string &detail = {});
    mutable std::mutex lock_;
    State state_;
    std::filesystem::path package_;
    std::atomic<bool> cancel_{false};
    std::thread thread_;
};

}
