// SPDX-License-Identifier: Apache-2.0
// Added by DQ8 Native Recomp (2026-12-26). Not part of IronGS.
//
// What each backend really asks of its API, counted at the call itself so that the three numbers mean the same (the
// counters of Core2GpuStats do not cover every backend). Recorded by one thread, the one that owns the renderer.
#pragma once

#include <cstdint>

namespace coregs::core2 {

enum class ApiCall : unsigned {
    draw, dispatch, barrier, copy, clear, map, pipeline, binding, constants, scissor, viewport, targets, submit, count
};
inline constexpr const char *kApiCallNames[] = {"draws",     "dispatches", "barreras", "copias",   "limpiezas", "mapeos", "pipelines",
                                                "enlaces",   "constantes", "tijeras",  "ventanas", "destinos",  "envios"};
inline std::uint64_t g_apiCalls[static_cast<unsigned>(ApiCall::count)] = {};

// Goes in front of the call: counted(ApiCall::draw, cmd)->DrawInstanced(...), counted(ApiCall::draw, vkCmdDraw)(...).
template <class T> T &counted(ApiCall what, T &callee) {
    ++g_apiCalls[static_cast<unsigned>(what)];
    return callee;
}

}  // namespace coregs::core2
