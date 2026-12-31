// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Se compila con ps2=ps2_aparte, igual que vif.cpp, vu_micro.cpp y gif.cpp (CMakeLists.txt). Aquí está lo que esos tres piden al resto del
// runtime: memoria propia para el VU1, y nada que llegue al EE, a las interrupciones ni a las colas, que ya los atiende la primera instancia.
#include "hle/vu1_aparte.hpp"

#include "dmac.hpp"
#include "gs/gif.hpp"
#include "gs/gs.hpp"
#include "gs/queue.hpp"
#include "hw.hpp"
#include "ps2/diagnostics.hpp"
#include "ps2/gs_observer.hpp"
#include "ps2/state.hpp"
#include "ps2/system.hpp"
#include "vif.hpp"
#include "vu_jit_web.hpp"
#include "vu_micro.hpp"

namespace ps2 {
Cpu g_cpu;
Options g_options;
Diagnostics *g_diagnostics = nullptr;
alignas(64) std::uint8_t g_vu0_code[4096], g_vu0_mem[4096], g_vu1_code[16384], g_vu1_mem[16384];
bool &time_vu_programs() { static bool off = false; return off; }
void add_subsystem_ns(Subsystem, std::uint64_t) {}
void thread_fault(const char *) {}
namespace dmac { void resume(int) {} }
namespace hw { void intc_raise(unsigned) {} }
namespace vu::jit {
bool g_dry = false;
std::int64_t g_escape = -1;
std::vector<std::uint32_t> *g_kicks = nullptr;
int mode() { return 0; }
ProgramFn compile(const std::uint8_t *, std::uint32_t) { return nullptr; }
}
namespace gs {
State g_state;
void signal(std::uint32_t, std::uint64_t) {}
void note_transfer(std::uint32_t, std::uint64_t) {}
void write(std::uint32_t, std::uint64_t) {}
void write_packed(std::uint32_t, const Reg128 &) {}
void write_image(const std::uint8_t *, std::uint32_t) {}
bool render_walk_needed() { return false; }
namespace {
struct Output final : Observer {
    alchemy::hle::aparte::Sink sink = nullptr;
    void *who = nullptr;
    void gif(int path, const std::uint8_t *data, std::size_t bytes) override { if (sink) sink(who, path, data, bytes); }
    void privileged(std::uint32_t, std::uint64_t) override {}
    void set_crt(std::uint32_t, std::uint32_t, std::uint32_t) override {}
    void vblank(bool) override {}
} g_output;
}
Observer *observer() { return &g_output; }
// Sin colas y en el papel del hilo del VU1: todo se ejecuta aquí y sale directo.
namespace queue {
void Ring::post(Type, std::uint32_t, std::uint32_t, const void *, std::uint32_t) {}
Ring &vu() { static Ring none; return none; }
Role &role() { static Role vu = Role::Vu; return vu; }
bool active() { return false; }
bool vu_active() { return true; }
bool &vu_renders() { static bool on = true; return on; }
void post(Type, std::uint32_t, std::uint32_t, const void *, std::uint32_t) {}
}
}
}

namespace alchemy::hle::aparte {

void connect(Sink sink, void *who) { ps2::gs::g_output.sink = sink, ps2::gs::g_output.who = who; }

void sync(const std::uint8_t *state, std::size_t bytes, std::uint32_t version, bool path3_masked) {
    ps2::state::Reader r(state, bytes);
    r.set_version(version);
    ps2::vif::state(r), ps2::vu::state(r);
    ps2::gif::drop_held(), ps2::gif::set_path3_masked(path3_masked);
}
void vif1(const std::uint8_t *data, std::uint32_t qwc, std::uint32_t skip) { ps2::vif::transfer(1, data, qwc, skip); }
void vif1_write(std::uint32_t reg, std::uint32_t value) { ps2::vif::write(1, reg, value); }
void gif(int path, const std::uint8_t *data, std::uint32_t qwc) { ps2::gif::transfer(path, data, qwc); }
void path3_idle() { ps2::gif::vif1_idle(); }
void vu_reset() { ps2::vif::reset_vu_side(), ps2::vu::reset(); }
std::size_t programs() { return ps2::vu::registered_programs(); }

}
