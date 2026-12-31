// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "intermediate.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>

namespace alchemy::cadence {
namespace {

constexpr std::uint32_t kMaxEdits = 1000;     // lo normal no llega a 200; más diferencias que esto: escenas distintas
constexpr float kMaxStep = 60.0f;             // unidades del juego por imagen; el héroe corre a 2
constexpr float kMaxStepByPlace = 8.0f;       // si la identidad se deduce solo del lugar en la lista: lo legítimo no pasa de 7, lo cruzado empieza en 17
constexpr float kMinTurn = 0.80f;             // coseno mínimo entre un eje y el siguiente
constexpr std::uint32_t kViewAddress = 0x18;  // vista de la cámara en la memoria del VU1

std::uint64_t mix(std::uint64_t h, std::uint64_t v) {
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    return h * 0xFF51AFD7ED558CCDull ^ h >> 33;
}
std::uint32_t op(std::uint32_t code) { return code >> 24 & 0x7F; }

std::uint32_t data_words(std::uint32_t code, std::uint32_t cycle) {
    const std::uint32_t num = code >> 16 & 0xFF ? code >> 16 & 0xFF : 256, imm = code & 0xFFFF;
    switch (op(code)) {
    case 0x20: return 1;
    case 0x30: case 0x31: return 4;
    case 0x4A: return num * 2;
    case 0x50: case 0x51: return (imm ? imm : 0x10000) * 4;
    default: break;
    }
    if ((op(code) & 0x60) != 0x60) return 0;
    const std::uint32_t vn = code >> 26 & 3, vl = code >> 24 & 3, cl = cycle & 0xFF, wl = cycle >> 8 & 0xFF;
    const std::uint32_t data = wl > cl && wl ? num / wl * cl + std::min(num % wl, cl) : num;
    const std::uint32_t bits = vn == 3 && vl == 3 ? 16 : (vn + 1) * (vl == 0 ? 32 : vl == 2 ? 8 : 16);
    return (data * bits + 31) / 32;
}

// Número normal o cero; los enteros pequeños y las marcas del VU no lo son, y se copian sin tocar.
// Coordenada o componente de matriz posible: cero o de 2^-30 a 2^24. En los mismos bloques viajan etiquetas GIF y enteros, que no se
// mezclan jamás.
bool real(std::uint32_t w) {
    const std::uint32_t e = w >> 23 & 0xFF;
    return (w & 0x7FFFFFFF) == 0 || (e > 0x60 && e < 0x98);
}
float f(std::uint32_t w) { return std::bit_cast<float>(w); }

float dot(const std::uint32_t *a, const std::uint32_t *b) { return f(a[0]) * f(b[0]) + f(a[1]) * f(b[1]) + f(a[2]) * f(b[2]); }
bool rotation_row(const std::uint32_t *q) {
    return real(q[0]) && real(q[1]) && real(q[2]) && (q[3] & 0x7FFFFFFF) == 0;
}
bool position_row(const std::uint32_t *q) { return real(q[0]) && real(q[1]) && real(q[2]) && q[3] == 0x3F800000; }

// Matriz de objeto, hueso o cámara: tres ejes y una posición. En las mismas direcciones viajan parámetros de textura y de recorte que, fila a
// fila, parecen ejes: mezclar los de dos objetos distintos dibujaba uno que nadie debía ver.
// Restos de redondeo tan pequeños como 1e-14 son normales en sus ejes, y con la forma completa ya no hay duda de qué son.
bool matrix_block(const std::uint32_t *q) {
    const auto number = [](std::uint32_t w) { const std::uint32_t e = w >> 23 & 0xFF; return (w & 0x7FFFFFFF) == 0 || (e > 0 && e < 0x98); };
    for (int r = 0; r < 16; r += 4)
        if (!number(q[r]) || !number(q[r + 1]) || !number(q[r + 2]) || (r < 12 ? (q[r + 3] & 0x7FFFFFFF) != 0 : q[r + 3] != 0x3F800000)) return false;
    return true;
}
bool lights_block(const std::uint32_t *q, std::uint32_t words) { return words == 12 && rotation_row(q) && rotation_row(q + 4) && rotation_row(q + 8); }

// Un objeto que aparece en otro sitio, o un cambio de plano, no es un movimiento.
bool jumps(const std::uint32_t *a, const std::uint32_t *b, std::uint32_t words, float limit) {
    for (std::uint32_t i = 0; i + 4 <= words; i += 4) {
        const auto *p = a + i, *q = b + i;
        if (position_row(p) && position_row(q)) {
            for (int k = 0; k < 3; ++k)
                if (std::fabs(f(p[k]) - f(q[k])) > limit) return true;
        } else if (rotation_row(p) && rotation_row(q)) {
            const float aa = dot(p, p), bb = dot(q, q);
            if (aa > 0.01f && bb > 0.01f && dot(p, q) < kMinTurn * std::sqrt(aa * bb)) return true;
        }
    }
    return false;
}

// La vista lleva el giro dentro de su traslación: en el campo, a 40.000 unidades del origen, girar dos grados la mueve miles. Lo que dice si
// la cámara ha saltado es dónde está, que se saca de la propia matriz.
bool view_jumps(const std::uint32_t *a, const std::uint32_t *b, float limit) {
    for (int r = 0; r < 12; r += 4) {
        if (std::fabs(dot(a + r, a + 12) - dot(b + r, b + 12)) > limit) return true;
        if (dot(a + r, b + r) < kMinTurn * std::sqrt(dot(a + r, a + r) * dot(b + r, b + r))) return true;
    }
    return false;
}

// Subsecuencia común más larga (Myers) sobre las claves. Devuelve los emparejamientos o nada si hay demasiadas diferencias.
bool align(const std::vector<Command> &a, const std::vector<Command> &b, std::vector<std::pair<std::uint32_t, std::uint32_t>> &out, std::uint32_t &edits) {
    const int n = static_cast<int>(a.size()), m = static_cast<int>(b.size());
    int head = 0, tail = 0;
    while (head < n && head < m && a[head].key == b[head].key) out.emplace_back(head, head), ++head;
    while (tail < n - head && tail < m - head && a[n - 1 - tail].key == b[m - 1 - tail].key) out.emplace_back(n - 1 - tail, m - 1 - tail), ++tail;
    const int N = n - head - tail, M = m - head - tail, limit = std::min<int>(N + M, kMaxEdits), off = limit + 1;
    if (N == 0 || M == 0) return edits = static_cast<std::uint32_t>(N + M), true;
    std::vector<int> v(static_cast<std::size_t>(2 * off + 1), 0);
    std::vector<std::vector<int>> trail;
    for (int d = 0; d <= limit; ++d) {
        trail.emplace_back(v.begin() + off - d - 1, v.begin() + off + d + 2);
        for (int k = -d; k <= d; k += 2) {
            int x = k == -d || (k != d && v[off + k - 1] < v[off + k + 1]) ? v[off + k + 1] : v[off + k - 1] + 1;
            while (x < N && x - k < M && a[head + x].key == b[head + x - k].key) ++x;
            v[off + k] = x;
            if (x < N || x - k < M) continue;
            edits = static_cast<std::uint32_t>(d);
            int cx = N, cy = M;
            for (int e = d; e >= 0; --e) {
                const auto &old = trail[e];  // v antes del paso e, centrado en e + 1
                const int kk = cx - cy, c = e + 1;
                const int pk = kk == -e || (kk != e && old[c + kk - 1] < old[c + kk + 1]) ? kk + 1 : kk - 1;
                const int px = e ? old[c + pk] : 0, py = e ? px - pk : 0;
                while (cx > px && cy > py && a[head + cx - 1].key == b[head + cy - 1].key) out.emplace_back(head + cx - 1, head + cy - 1), --cx, --cy;
                cx = px, cy = py;
            }
            return true;
        }
    }
    return false;
}

// Los registros que escribe un camino del GIF, envío tras envío: un paquete puede seguir en el siguiente.
struct Registers {
    std::uint64_t regs = 0;
    std::uint32_t kind = 0, count = 1, at = 0, left = 0;  // registro por el que va, y cuántos (o cuartetos de imagen) quedan
    // Con PRE, la etiqueta escribe PRIM.
    template <class Fn> void read(const std::uint32_t *w, std::uint32_t words, Fn &&fn) {
        for (std::uint32_t i = 0; i + 4 <= words; i += 4) {
            if (!left) {
                const std::uint64_t tag = w[i] | static_cast<std::uint64_t>(w[i + 1]) << 32;
                regs = w[i + 2] | static_cast<std::uint64_t>(w[i + 3]) << 32, kind = tag >> 58 & 3, count = tag >> 60 ? static_cast<std::uint32_t>(tag >> 60) : 16, at = 0;
                left = (tag & 0x7FFF) * (kind >= 2 ? 1 : count);
                if (left && !kind && tag >> 46 & 1) fn(0u, static_cast<std::uint32_t>(tag >> 47 & 0x7FF));
            } else if (kind >= 2) {
                --left;
            } else {
                for (std::uint32_t k = 0; k < (kind ? 2u : 1u) && left; ++k, --left, at = (at + 1) % count) {
                    const std::uint32_t reg = regs >> 4 * at & 15;
                    fn(!kind && reg == 14 ? w[i + 2] & 0xFF : reg, w[i + k * 2]);
                }
            }
        }
    }
};

// TEX0 de color, no de paleta: en los 8 bits altos de la imagen que se ve, el juego guarda texturas.
constexpr std::uint32_t target(std::uint32_t frame) { return (frame & 0x1FF) << 5 | (frame >> 16 & 0x3F) << 14; }
constexpr std::uint32_t kUnknown = ~0u;  // lo dejó puesto otro camino
constexpr bool picture(std::uint32_t tex0) { return (tex0 >> 20 & 0x3F) <= 1; }

bool same_tags(const std::uint32_t *a, const std::uint32_t *b, std::uint32_t words) {
    for (std::uint32_t i = 0; i + 4 <= words;) {
        if (std::memcmp(a + i, b + i, 16)) return false;
        const std::uint32_t loops = b[i] & 0x7FFF, kind = b[i + 1] >> 26 & 3, count = b[i + 1] >> 28 ? b[i + 1] >> 28 : 16;
        i += 4 + (kind >= 2 ? loops * 4 : kind == 1 ? (loops * count + 1) / 2 * 4 : loops * count * 4);
    }
    return true;
}

// Paquete GIF que el EE manda ya proyectado (partículas, sombras, rótulos). Solo si los dos tienen exactamente las mismas
// etiquetas: entonces cada vértice es el mismo, y se mezclan sus coordenadas de pantalla.
void blend_screen(const std::uint32_t *a, const std::uint32_t *b, std::uint32_t *o, std::uint32_t words, float t) {
    constexpr int kJump = 48 * 16;  // en dieciseisavos de píxel
    const auto mixed = [t](std::int32_t x, std::int32_t y) { return x + static_cast<std::int32_t>(std::lround(static_cast<float>(y - x) * t)); };
    const auto position = [&](std::uint32_t *to, std::uint32_t ax, std::uint32_t ay, std::uint32_t bx, std::uint32_t by, bool joined) {
        const int x0 = static_cast<int>(ax & 0xFFFF), y0 = static_cast<int>(ay & 0xFFFF), x1 = static_cast<int>(bx & 0xFFFF), y1 = static_cast<int>(by & 0xFFFF);
        if (std::abs(x0 - x1) > kJump || std::abs(y0 - y1) > kJump) return;
        const auto x = static_cast<std::uint32_t>(mixed(x0, x1)), y = static_cast<std::uint32_t>(mixed(y0, y1));
        if (joined) to[0] = x | y << 16;
        else to[0] = (to[0] & 0xFFFF0000) | x, to[1] = (to[1] & 0xFFFF0000) | y;
    };
    for (std::uint32_t i = 0; i + 4 <= words;) {
        const std::uint64_t tag = b[i] | static_cast<std::uint64_t>(b[i + 1]) << 32, regs = b[i + 2] | static_cast<std::uint64_t>(b[i + 3]) << 32;
        const std::uint32_t loops = tag & 0x7FFF, kind = tag >> 58 & 3, count = tag >> 60 ? static_cast<std::uint32_t>(tag >> 60) : 16;
        i += 4;
        if (kind >= 2) { i += loops * 4; continue; }
        if (kind == 1) { i += (loops * count + 1) / 2 * 4; continue; }
        for (std::uint32_t n = 0; n < loops * count && i + 4 <= words; ++n, i += 4) {
            const std::uint32_t reg = regs >> 4 * (n % count) & 15;
            if (reg == 4 || reg == 5) position(o + i, a[i], a[i + 1], b[i], b[i + 1], false);
            else if (reg == 14 && a[i + 2] == b[i + 2] && (b[i + 2] == 4 || b[i + 2] == 5 || b[i + 2] == 0xC || b[i + 2] == 0xD))
                position(o + i, a[i], a[i] >> 16, b[i], b[i] >> 16, true);
        }
    }
}

}

void Scene::parse() {
    commands.clear();
    interrupts.clear();
    sources.clear();
    draws = 0;
    std::uint32_t cycle = 0x101;
    Registers direct;
    std::uint32_t prim = 0, tex0[2] = {~0u, ~0u}, frame[2] = {kUnknown, kUnknown};
    const auto count = static_cast<std::uint32_t>(words.size());
    for (std::uint32_t i = 0; i < count;) {
        const std::uint32_t code = words[i];
        if (code == 0) { ++i; continue; }
        if (code >> 31) interrupts.push_back(i);
        if (op(code) == 1) cycle = code & 0xFFFF;
        Command c{code & 0x7FFFFFFF, i + 1, data_words(code, cycle), 0, false};
        if (c.at + c.words > count) break;
        const std::uint32_t o = op(code);
        draws += o == 0x14 || o == 0x15 || o == 0x17;
        if (o == 0x50 || o == 0x51) direct.read(words.data() + c.at, c.words, [&](std::uint32_t reg, std::uint32_t value) {
            if (reg == 0) prim = value;
            else if (reg == 6 || reg == 7) tex0[reg - 6] = value;
            else if (reg == 0x4C || reg == 0x4D) frame[reg - 0x4C] = target(value);
            else if ((reg == 4 || reg == 5) && prim & 16) {  // vértice que dibuja, con textura
                const std::uint32_t context = prim >> 9 & 1;
                const Source s{tex0[context] & 0xFFFFF, frame[context]};
                if (picture(tex0[context]) && (sources.empty() || !(sources.back() == s))) sources.push_back(s);
            }
        });
        // Las matrices van en V4_32 a direcciones fijas; la geometría, al doble búfer (bit 15).
        c.matrix = o == 0x6C && !(code & 0x8000);
        if (!c.matrix) {
            c.key = mix(c.code, c.words);
            const std::uint32_t step = std::max(1u, c.words / 16);
            for (std::uint32_t k = 0; k < c.words; k += step) c.key = mix(c.key, words[c.at + k]);
        }
        commands.push_back(c);
        i = c.at + c.words;
    }
    // Una matriz se reconoce por la geometría que la usa, no por su contenido, que es justo lo que cambia. Un solo envío no basta: muchos
    // objetos empiezan con el mismo encabezado.
    for (std::size_t i = 0; i < commands.size(); ++i) {
        if (!commands[i].matrix) continue;
        std::uint64_t key = mix(commands[i].code, 0x4D41545249585Aull);
        int seen = 0;
        for (std::size_t k = i + 1; k < commands.size() && seen < 4; ++k) {
            if (commands[k].matrix) {
                if (seen) break;
                continue;
            }
            if (commands[k].words && op(commands[k].code) != 0x20) key = mix(key, commands[k].key), ++seen;
        }
        commands[i].key = key;
    }
}

bool Scene::feeds(const std::vector<std::uint32_t> &shown, const std::vector<std::uint32_t> &work) const {
    const auto in = [](const std::vector<std::uint32_t> &v, std::uint32_t x) { return std::find(v.begin(), v.end(), x) != v.end(); };
    return std::any_of(sources.begin(), sources.end(), [&](const Source &s) { return in(shown, s.texture) && (s.frame == kUnknown || in(work, s.frame)); });
}

void frame_targets(const std::uint32_t *words, std::uint32_t count, std::vector<std::uint32_t> &out, std::vector<std::uint32_t> &read) {
    Registers().read(words, count, [&](std::uint32_t reg, std::uint32_t value) {
        if (reg == 0x4C || reg == 0x4D) out.push_back(target(value));     // FRAME
        if (reg == 6 || reg == 7) read.push_back(value & 0xFFFFF);  // TEX0
    });
}

Match match(const Scene &before, const Scene &after) {
    const auto start = std::chrono::steady_clock::now();
    Match m;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> same;
    if (!align(before.commands, after.commands, same, m.edits)) m.cut = true;
    std::sort(same.begin(), same.end());
    for (const auto &c : after.commands) m.matrices += c.matrix;
    bool held_object = false;
    const auto add = [&](const Command &a, const Command &b, float limit) {
        const auto *p = before.words.data() + a.at, *q = after.words.data() + b.at;
        if (b.matrix) ++m.matched;
        if (!std::memcmp(p, q, b.words * 4)) return;
        const bool direct = op(b.code) == 0x50 || op(b.code) == 0x51;
        if (!b.matrix && !direct) return;  // vértices: otra pieza del mapa puede tener la misma forma
        const bool view = b.matrix && (b.code & 0x3FF) == kViewAddress && b.words >= 16 && matrix_block(p) && matrix_block(q);
        const auto leaps = [&](float most) { return view ? view_jumps(p, q, most) : jumps(p, q, b.words, most); };
        bool hold = b.matrix && leaps(limit);
        // Con la matriz de un objeto van detrás sus luces y parámetros: si en ese sitio de la lista hay ahora otro, se queda todo.
        if (b.matrix && b.words >= 16 && matrix_block(p) && matrix_block(q)) held_object = hold;
        else if (b.matrix && held_object) hold = true;
        if (direct && !same_tags(p, q, b.words)) return;
        if (b.matrix) ++m.moved, m.held += hold;
        if (hold && (b.code & 0x3FF) == kViewAddress && leaps(kMaxStep)) m.cut = true;
        if (!hold) m.pairs.push_back({a.at, b.at, b.words, direct});
    };
    std::uint32_t i = 0, j = 0;
    const auto gap = [&](std::uint32_t i2, std::uint32_t j2) {
        // Entre dos anclas, lo que tenga la misma forma y otro contenido es lo mismo en otro momento.
        bool alike = i2 - i == j2 - j;
        for (std::uint32_t k = 0; alike && k < i2 - i; ++k)
            alike = before.commands[i + k].code == after.commands[j + k].code && before.commands[i + k].words == after.commands[j + k].words;
        if (alike)
            for (std::uint32_t k = 0; k < i2 - i; ++k)
                if (const auto &c = after.commands[j + k]; c.words && op(c.code) != 0x4A) add(before.commands[i + k], c, kMaxStepByPlace);
    };
    for (const auto &[x, y] : same) {
        gap(x, y);
        if (after.commands[y].matrix) add(before.commands[x], after.commands[y], kMaxStep);
        i = x + 1, j = y + 1;
    }
    gap(static_cast<std::uint32_t>(before.commands.size()), static_cast<std::uint32_t>(after.commands.size()));
    m.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return m;
}

void blend(const Scene &before, const Scene &after, const Match &m, float t, std::vector<std::uint32_t> &out) {
    out = before.words;
    // Una orden con interrupción detiene el VIF hasta que contesta el juego, que de estas imágenes no sabe nada.
    for (const auto i : before.interrupts) out[i] &= 0x7FFFFFFF;
    out.resize((out.size() + 3) / 4 * 4, 0);
    for (const auto &p : m.pairs) {
        const auto *a = before.words.data() + p.old_at, *b = after.words.data() + p.new_at;
        auto *o = out.data() + p.old_at;
        if (p.screen) { blend_screen(a, b, o, p.words, t); continue; }
        const bool lights = lights_block(a, p.words) && lights_block(b, p.words);
        const bool view = (before.words[p.old_at - 1] & 0x3FF) == kViewAddress;
        for (std::uint32_t block = 0; block + 12 <= p.words; block += 16) {
            const bool matrix = block + 16 <= p.words && matrix_block(a + block) && matrix_block(b + block);
            if (!matrix && !lights) continue;
            for (std::uint32_t i = block; i < block + (matrix ? 16 : 12); i += 4) {
                for (std::uint32_t k = i; k < i + 3; ++k)
                    if (a[k] != b[k]) o[k] = std::bit_cast<std::uint32_t>(f(a[k]) + (f(b[k]) - f(a[k])) * t);
                // La media de dos ejes girados sale corta: se le devuelve su longitud. En la cámara no: su traslación ya lleva el giro
                // dentro, y mezclados igual cada punto va en línea recta de una imagen a la otra.
                if (view || i == block + 12 || !std::memcmp(a + i, b + i, 12)) continue;
                const float want = std::sqrt(dot(a + i, a + i)) * (1 - t) + std::sqrt(dot(b + i, b + i)) * t, have = std::sqrt(dot(o + i, o + i));
                if (have > 1e-6f)
                    for (int k = 0; k < 3; ++k) o[i + k] = std::bit_cast<std::uint32_t>(f(o[i + k]) * want / have);
            }
        }
    }
}

}
