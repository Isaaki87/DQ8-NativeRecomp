// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launcher/builder.hpp"
#include "ee/native_code.hpp"
#include "launcher/disc.hpp"
#include "launcher/process.hpp"
#include "simd/cpu_features.hpp"
#include "util/files.hpp"
#include "util/sha256.hpp"

#include <algorithm>
#include <cstring>
#include <deque>
#include <fstream>
#include <sstream>

#define NOMINMAX
#include <windows.h>

namespace alchemy::launcher {
namespace fs = std::filesystem;
namespace {
using Failure = Builder::Failure;
struct Stop { Failure why; std::string detail; };

std::string text_of(const fs::path &f) {
    const auto b = util::read_file(f, 64u << 20);
    return {b.begin(), b.end()};
}
std::string sha(const util::Bytes &b) { return util::hex(util::sha256(b)); }
std::string sha(const std::string &s) { return util::hex(util::sha256({reinterpret_cast<const std::uint8_t *>(s.data()), s.size()})); }
void write(const fs::path &f, const util::Bytes &b) {
    std::error_code ec;
    fs::create_directories(f.parent_path(), ec);
    std::ofstream o(f, std::ios::binary | std::ios::trunc);
    if (!o.write(reinterpret_cast<const char *>(b.data()), static_cast<std::streamsize>(b.size())) || !o.flush()) throw Stop{Failure::space, util::to_utf8(f)};
}
std::vector<fs::path> list(const fs::path &folder, const wchar_t *extension) {
    std::vector<fs::path> v;
    std::error_code ec;
    for (const auto &e : fs::directory_iterator(folder, ec)) if (e.path().extension() == extension) v.push_back(e.path());
    std::sort(v.begin(), v.end());
    return v;
}

// La huella del código traducido, como la escribe tools/nativo/generar.py: es parte de la identidad de los estados guardados.
std::string code_id(const fs::path &folder) {
    std::vector<fs::path> files = list(folder, L".cpp"), headers = list(folder, L".hpp");
    files.insert(files.end(), headers.begin(), headers.end());
    std::sort(files.begin(), files.end(), [](const auto &a, const auto &b) { return a.filename().string() < b.filename().string(); });
    std::string all;
    for (const auto &f : files) {
        const auto h = util::sha256(util::read_file(f, 64u << 20));
        all += f.filename().string(), all.append(reinterpret_cast<const char *>(h.data()), h.size());
    }
    return sha(all).substr(0, 16);
}

// Cada programa VU1 son trozos del ELF en posiciones fijas (tools/nativo/vu1_receta.py).
void vu1_programs(const util::Bytes &elf, const std::string &recipe, const fs::path &folder) {
    std::istringstream lines(recipe);
    for (std::string line; std::getline(lines, line);) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream in(line);
        std::string name, hash, piece;
        std::size_t bytes = 0;
        in >> name >> bytes >> hash;
        util::Bytes b(std::min<std::size_t>(bytes, 65536));
        while (in >> piece) {
            unsigned long long to = 0, n = 0, from = 0;
            if (std::sscanf(piece.c_str(), "%llx:%llx:%llx", &to, &n, &from) != 3 || to + n > b.size() || from + n > elf.size()) throw Stop{Failure::kit, "vu1_receta.txt"};
            std::memcpy(b.data() + to, elf.data() + from, n);
        }
        if (sha(b).substr(0, 32) != hash) throw Stop{Failure::disc, name};
        write(folder / name, b);
    }
}
}

fs::path Places::elf() const {
    std::error_code ec;
    const auto own = adventure / "SLES_539.74.elf";
    return fs::exists(own, ec) ? own : root / "generated" / "SLES_539.74.elf";
}

Places find_places() {
    wchar_t b[32768];
    const DWORD n = GetModuleFileNameW(nullptr, b, 32768);
    Places p;
    p.exe = fs::path(std::wstring(b, n)), p.root = p.exe.parent_path();
    std::error_code ec;
    for (auto d = p.root;; d = d.parent_path()) {
        if (fs::is_directory(d / "temas", ec)) { p.root = d; break; }
        if (d == d.parent_path()) break;
    }
    p.adventure = p.root / "aventura";
    return p;
}

Builder::~Builder() {
    cancel_ = true;
    if (thread_.joinable()) thread_.join();
}

Builder::State Builder::state() const {
    std::lock_guard g(lock_);
    State s = state_;
    if (s.running) s.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began_).count();
    return s;
}

void Builder::start(const Places &places, const fs::path &iso, const fs::path &data) {
    if (thread_.joinable()) {
        if (state().running) return;
        thread_.join();
    }
    cancel_ = false;
    {
        std::lock_guard g(lock_);
        const unsigned change = state_.change + 1;
        state_ = {}, state_.running = true, state_.change = change, began_ = std::chrono::steady_clock::now();
    }
    thread_ = std::thread([=, this] {
        Failure why = Failure::none;
        std::string detail;
        try { work(places, iso, data); }
        catch (const Stop &s) { why = s.why, detail = s.detail; }
        catch (const std::exception &e) { why = Failure::translate, detail = e.what(); }
        std::lock_guard g(lock_);
        state_.done = why == Failure::none;
        state_.failure = why != Failure::none && cancel_ ? Failure::cancelled : why, state_.detail = cancel_ ? "" : detail;
        state_.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began_).count();
        state_.running = false, ++state_.change;
    });
}

void Builder::enter(Step s, int total) {
    if (cancel_) throw Stop{Failure::cancelled, {}};
    std::lock_guard g(lock_);
    state_.step = s, state_.made = 0, state_.total = total;
}
void Builder::advance() {
    std::lock_guard g(lock_);
    ++state_.made;
}

void Builder::work(const Places &p, const fs::path &iso, const fs::path &data) {
    std::error_code ec;
    const fs::path kit = p.root / "kit", temp = p.adventure / "temporal", source = temp / "codigo", objects = temp / "objetos";
    fs::create_directories(data / "config", ec);
    std::ofstream log(data / "config" / "recompilacion.log", std::ios::binary | std::ios::trunc);
    std::mutex log_lock;

    // Una descarga incompleta o un antivirus demasiado celoso se ven aquí, y no a media compilación.
    std::vector<std::array<std::string, 2>> files;
    if (fs::exists(kit / "kit.txt", ec)) {
        std::istringstream in(text_of(kit / "kit.txt"));
        for (std::string hash, bytes, name; in >> hash >> bytes && std::getline(in >> std::ws, name);) files.push_back({hash, name});
    }
    if (files.empty()) throw Stop{Failure::kit, "kit"};
    enter(Step::check, static_cast<int>(files.size()));
    std::string bad;
    for (const auto &[hash, name] : files) {
        if (cancel_) break;
        const auto f = kit / util::from_utf8(name);
        if (!fs::exists(f, ec) || sha(util::read_file(f, 1u << 30)) != hash) bad += (bad.empty() ? "" : "\n") + name;
        advance();
    }
    if (!bad.empty()) throw Stop{Failure::kit, bad.substr(0, 400)};
    if (text_of(kit / "id.txt") != ee::module_id()) throw Stop{Failure::kit, "kit/id.txt"};
    fs::create_directories(p.adventure, ec);
    if (const auto s = fs::space(p.adventure, ec); !ec && s.available < 1'000'000'000ull) throw Stop{Failure::space, {}};

    const auto run = [&](const fs::path &program, const std::vector<std::string> &args, std::string &said) {
        std::deque<std::string> last;
        std::string all;
        const int code = run_process({program, args, temp, {}, true}, [&](const std::string &line) {
            all += line + '\n';
            const bool error = line.find("rror") != std::string::npos;
            if (error || last.empty() || last.back().find("rror") == std::string::npos) last.push_back(line.substr(0, 220));
            while (last.size() > 3) last.pop_front();
        }, cancel_);
        said.clear();
        for (const auto &l : last) said += (said.empty() ? "" : "\n") + l;
        std::lock_guard g(log_lock);
        log << "\n> " << util::to_utf8(program.filename());
        for (const auto &a : args) log << ' ' << a;
        log << '\n' << all << "= " << code << std::endl;
        return code == 0 && !cancel_;
    };
    const auto u8 = [](const fs::path &f) { const auto u = f.generic_u8string(); return std::string(u.begin(), u.end()); };
    std::string said;

    enter(Step::extract);
    fs::remove_all(source, ec);
    util::Bytes elf;
    std::istringstream pieces(text_of(kit / "disco.txt"));
    for (std::string name, hash, to; pieces >> name >> hash >> to;) {
        util::Bytes b;
        try { b = read_disc_file(iso, name); } catch (const std::exception &e) { throw Stop{Failure::disc, e.what()}; }
        if (sha(b) != hash) throw Stop{Failure::disc, name};
        write(source / to, b);
        if (elf.empty()) elf = std::move(b);
    }
    vu1_programs(elf, text_of(kit / "vu1_receta.txt"), source / "programas");

    enter(Step::translate);
    // Rutas relativas a la carpeta de trabajo: los traductores leen sus argumentos en la página de códigos de Windows, y la carpeta del usuario puede llevar cualquier letra.
    const std::string here = u8(source.lexically_relative(temp));
    if (!run(kit / "bin/eerecomp.exe", {here + "/SLES_539.74.elf", "--overlays", here + "/overlays", "--out", here + "/ee"}, said) ||
        !run(kit / "bin/vurecomp.exe", {here + "/programas", here + "/vu1", here + "/vu1_rapido"}, said)) throw Stop{Failure::translate, said};
    // WHACK envuelve dos unidades (src/whack/ee_hooks.cpp): si la traducción cambiara de reparto, tiene que fallar aquí.
    const std::string table = text_of(source / "ee/table.cpp");
    for (const char *unit : {"0x00358000u, 16384u, &unit_0096,", "0x0035C000u, 16384u, &unit_0097,"}) if (table.find(unit) == std::string::npos) throw Stop{Failure::translate, unit};

    const auto cpu = simd::detect();
    const std::string isa = cpu.usable(simd::Isa::Avx2) ? "avx2" : cpu.usable(simd::Isa::Sse41) ? "sse41" : "sse2", ee_id = code_id(source / "ee"), vu1_id = code_id(source / "vu1");
    // Lo compilado en un intento que se cortó vale si nada ha cambiado.
    const std::string key = std::string(ee::module_id()) + ' ' + ee_id + ' ' + vu1_id + ' ' + code_id(source / "vu1_rapido") + ' ' + isa;
    if (!fs::exists(objects / "clave.txt", ec) || text_of(objects / "clave.txt") != key) fs::remove_all(objects, ec), write(objects / "clave.txt", {key.begin(), key.end()});

    struct Piece { fs::path file; std::vector<std::string> args; };
    std::vector<Piece> work;
    std::vector<std::string> vu1{"-DPS2_ISA_NAMESPACE=isa_" + isa};
    if (isa != "sse2") vu1.push_back(isa == "avx2" ? "-mavx2" : "-msse4.1");
    std::vector<std::string> ours = vu1;
    ours.push_back("-Dgen=gen_ee");
    vu1.insert(vu1.end(), {"-include", u8(kit / "include/ee/vu1_rapido.hpp")});
    for (const auto &f : list(source / "ee", L".cpp")) {
        work.push_back({f, ours});
        if (const auto s = f.stem().string(); s == "unit_0096" || s == "unit_0097") work.back().args.push_back("-D" + s + "=" + s + "_original");
    }
    work.push_back({kit / "fuente/ee_hooks.cpp", ours});
    for (const auto &f : list(source / "vu1_rapido", L".cpp")) work.push_back({f, vu1});
    work.push_back({kit / "fuente/modulo.cpp", {"-DALCHEMY_MODULO_ID=\"" + std::string(ee::module_id()) + "\"", "-DALCHEMY_EE_ID=\"" + ee_id + "\"", "-DALCHEMY_VU1_ID=\"" + vu1_id + "\"", "-DALCHEMY_ISA=\"" + isa + "\""}});

    // Las opciones son las de CMakeLists.txt; el sistema de destino se fija para no depender de lo que haya instalado.
    const std::vector<std::string> common{"--target=x86_64-pc-windows-msvc", "-fms-compatibility-version=19.44", "-nostdinc", "-isystem", u8(kit / "clang/include"), "-isystem", u8(kit / "estandar"), "-isystem", u8(kit / "include"),
                                          "-isystem", u8(source / "ee"), "-std=gnu++20", "-O3", "-DNDEBUG", "-ffp-contract=off"};
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m, GlobalMemoryStatusEx(&m);  // una pieza puede pedir más de 1 GB: tantas a la vez como quepan, y un núcleo libre
    const int jobs = std::clamp(std::min(static_cast<int>(std::thread::hardware_concurrency()) - 1, static_cast<int>(m.ullTotalPhys / 1'300'000'000ull)), 1, 32);
    enter(Step::compile, static_cast<int>(work.size()));
    std::atomic<std::size_t> next{0};
    std::atomic<bool> failed{false};
    std::string first;
    std::vector<std::thread> pool;
    for (int i = 0; i < jobs; ++i) pool.emplace_back([&] {
        for (std::size_t at; !failed && !cancel_ && (at = next++) < work.size();) {
            const auto object = objects / (work[at].file.stem().string() + ".obj"), fresh = objects / (work[at].file.stem().string() + ".nuevo");
            std::error_code e;
            std::string why;
            if (!fs::exists(object, e)) {
                std::vector<std::string> args = common;
                args.insert(args.end(), work[at].args.begin(), work[at].args.end());
                args.insert(args.end(), {"-c", u8(work[at].file), "-o", u8(fresh)});
                if (run(kit / "clang/bin/clang.exe", args, why)) fs::rename(fresh, object, e);
                if (!fs::exists(object, e)) {
                    std::lock_guard g(log_lock);
                    if (!failed.exchange(true)) first = why;
                    return;
                }
            }
            advance();
        }
    });
    for (auto &t : pool) t.join();
    if (failed || cancel_) throw Stop{Failure::compile, first};

    enter(Step::link);
    std::string names;
    for (const auto &w : work) names += "\"" + u8(objects.lexically_relative(temp)) + "/" + w.file.stem().string() + ".obj\"\n";  // también relativas: el enlazador falla igual
    write(objects / "piezas.rsp", {names.begin(), names.end()});
    const auto made = temp / "aventura.dll";
    if (!run(kit / "clang/bin/lld-link.exe", {"/DLL", "/NOENTRY", "/NODEFAULTLIB", "/OPT:REF", "/Brepro", "/OUT:" + made.filename().string(), "@" + u8((objects / "piezas.rsp").lexically_relative(temp))}, said)) throw Stop{Failure::compile, said};

    // Un arranque de verdad, sin ventana ni partidas: el código traducido, la tarjeta gráfica y los shaders, que quedan guardados.
    enter(Step::verify);
    const auto trial = temp / "comprobacion";
    std::string engine, result;
    const int code = run_process({p.exe, {"jugar", "--modulo", u8(made), "--elf", u8(source / "SLES_539.74.elf"), "--iso", util::to_utf8(iso), "--perfiles", u8(trial), "--perfil", "comprobacion", "--gs", "hardware", "--cpu", "nativo", "--vu1", "nativo", "--sin-sonido", "--reloj",
                                          "1000000000", "--parar", "700", "--cache-shaders", u8(data / "cache" / "shaders")}, p.root, {}}, [&](const std::string &line) {
        log << line << '\n';
        if (line.starts_with("motor=")) engine = line;
        if (line.starts_with("resultado=") || line.starts_with("error")) result = line;
    }, cancel_);
    if (code != 0 || engine.find("motor=nativo") == std::string::npos) throw Stop{Failure::verify, engine + "\n" + result};

    // La anterior solo se quita cuando la nueva ya ha arrancado.
    const auto old = p.adventure / "aventura.anterior.dll";
    fs::remove(old, ec);
    const bool had = fs::exists(p.module(), ec);
    if (had) fs::rename(p.module(), old, ec);
    if (!had || !ec) fs::rename(made, p.module(), ec);
    if (!ec) fs::rename(source / "SLES_539.74.elf", p.adventure / "SLES_539.74.elf", ec);
    if (ec) {
        const std::string why = ec.message();
        if (had && !fs::exists(p.module(), ec)) fs::rename(old, p.module(), ec);
        throw Stop{Failure::replace, why};
    }
    fs::remove(old, ec);
    fs::remove_all(temp, ec);  // código traducido, objetos y prueba: todo se puede rehacer
}

}
