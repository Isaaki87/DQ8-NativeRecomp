#include "ps2/vu_ops.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace fs = std::filesystem;

namespace {

constexpr std::uint32_t kMask = 16383u;
constexpr int kAcc = 32;

// Two translations of each program. The reference one gives the identity of the saved states and is what every change is compared with; the fast one,
// with the same results, is what gets compiled: flags resolved here, cross products on vectors and versions().
bool g_fast = false;

struct Program {
    std::uint64_t key;
    std::uint32_t entry;
    std::vector<std::uint8_t> code;
};

std::uint32_t word(const std::vector<std::uint8_t> &code, std::uint32_t at) {
    std::uint32_t v;
    std::memcpy(&v, code.data() + (at & kMask), 4);
    return v;
}

std::string label(std::uint32_t pc) { return std::format("L_{:04X}", pc); }

const char *const kLane = "xyzw";

bool lane(unsigned dest, int i) { return dest & (8u >> i); }

struct Upper {
    std::string pre, post;
    bool sets_flags = false;
    int target = -1;
    unsigned mask = 0;
    bool normalized = false;
    std::vector<int> shadow_reads;
};

std::string vf(unsigned i, int lane_index) {
    if (!i) return lane_index == 3 ? "0x3F800000u" : "0u";
    return std::format("r.vf[{}].w[{}]", i, lane_index);
}

std::string vreg(unsigned i) { return i ? std::format("vload(r.vf[{}])", i) : "v4u{0u, 0u, 0u, 0x3F800000u}"; }

std::string shadow(int reg) { return reg == kAcc ? "nacc" : std::format("n{}", reg); }
std::string raw(int reg) { return reg == kAcc ? "r.acc" : std::format("r.vf[{}]", reg); }

std::string lane_mask(unsigned d) {
    std::string mask = "v4u{";
    for (int i = 0; i < 4; ++i) mask += std::string(i ? ", " : "") + (lane(d, i) ? "0xFFFFFFFFu" : "0u");
    return mask + "}";
}

// The operands of a cross product: yzx of one by zxy of the other.
std::string crossed(const std::string &s, const std::string &t) {
    return std::format("__builtin_shufflevector({0}, {0}, 1, 2, 0, 3), __builtin_shufflevector({1}, {1}, 2, 0, 1, 3)", s, t);
}

Upper upper(std::uint32_t hi, bool flags_live, bool guard = false, bool lazy = false) {
    Upper u;
    // guard: flags no instruction of this program reads; computed only when VU1 memory reads flags (fon)
    const bool wrap = guard && !flags_live;
    flags_live = flags_live || guard;
    const auto fon = [wrap](const std::string &s) { return wrap ? "if (fon) { " + s + "} " : s; };
    // lazy: no instruction of this program can read this MAC/STATUS (only the state left at an exit, a kick or the
    // next flag access): accumulate it (LazyFlags) instead of computing it and recording it in the flag pipeline.
    const auto vset = [lazy](const std::string &x, unsigned d) {
        return lazy ? std::format("lz.add({}, {}u); ", x, d) : std::format("vflags(r, {}, {}u); fl.set_mac(r.mac, r.status); ", x, d);
    };
    const unsigned dest = (hi >> 21) & 15u, ft = (hi >> 16) & 31u, fs = (hi >> 11) & 31u, fd = (hi >> 6) & 31u, bc = hi & 3u;
    const unsigned funct = hi & 63u;
    enum Kind { Nop, Add, Sub, Madd, Msub, Max, Min, Mul, Abs, Ftoi, Itof, Clip, Opmula, Opmsub } kind = Nop;
    enum Src { Vec, Bc, Q, I } src = Vec;
    int target = -1;
    bool flags = false;
    int frac = 0;
    static const int kFrac[4] = {0, 4, 12, 15};
    const auto set = [&](Kind k, Src s, int t, bool f) {
        kind = k;
        src = s;
        target = t;
        flags = f;
    };
    if (funct < 0x3C) {
        switch (funct) {
        case 0x00: case 0x01: case 0x02: case 0x03: set(Add, Bc, fd, true); break;
        case 0x04: case 0x05: case 0x06: case 0x07: set(Sub, Bc, fd, true); break;
        case 0x08: case 0x09: case 0x0A: case 0x0B: set(Madd, Bc, fd, true); break;
        case 0x0C: case 0x0D: case 0x0E: case 0x0F: set(Msub, Bc, fd, true); break;
        case 0x10: case 0x11: case 0x12: case 0x13: set(Max, Bc, fd, false); break;
        case 0x14: case 0x15: case 0x16: case 0x17: set(Min, Bc, fd, false); break;
        case 0x18: case 0x19: case 0x1A: case 0x1B: set(Mul, Bc, fd, true); break;
        case 0x1C: set(Mul, Q, fd, true); break;
        case 0x1D: set(Max, I, fd, false); break;
        case 0x1E: set(Mul, I, fd, true); break;
        case 0x1F: set(Min, I, fd, false); break;
        case 0x20: set(Add, Q, fd, true); break;
        case 0x21: set(Madd, Q, fd, true); break;
        case 0x22: set(Add, I, fd, true); break;
        case 0x23: set(Madd, I, fd, true); break;
        case 0x24: set(Sub, Q, fd, true); break;
        case 0x25: set(Msub, Q, fd, true); break;
        case 0x26: set(Sub, I, fd, true); break;
        case 0x27: set(Msub, I, fd, true); break;
        case 0x28: set(Add, Vec, fd, true); break;
        case 0x29: set(Madd, Vec, fd, true); break;
        case 0x2A: set(Mul, Vec, fd, true); break;
        case 0x2B: set(Max, Vec, fd, false); break;
        case 0x2C: set(Sub, Vec, fd, true); break;
        case 0x2D: set(Msub, Vec, fd, true); break;
        case 0x2E: set(Opmsub, Vec, fd, true); break;
        case 0x2F: set(Min, Vec, fd, false); break;
        default: break;
        }
    } else {
        const unsigned index = ((hi >> 6) & 31u) * 4u + (funct & 3u);
        switch (index) {
        case 0x00: case 0x01: case 0x02: case 0x03: set(Add, Bc, kAcc, true); break;
        case 0x04: case 0x05: case 0x06: case 0x07: set(Sub, Bc, kAcc, true); break;
        case 0x08: case 0x09: case 0x0A: case 0x0B: set(Madd, Bc, kAcc, true); break;
        case 0x0C: case 0x0D: case 0x0E: case 0x0F: set(Msub, Bc, kAcc, true); break;
        case 0x10: case 0x11: case 0x12: case 0x13: set(Itof, Vec, static_cast<int>(ft), false); frac = kFrac[index & 3u]; break;
        case 0x14: case 0x15: case 0x16: case 0x17: set(Ftoi, Vec, static_cast<int>(ft), false); frac = kFrac[index & 3u]; break;
        case 0x18: case 0x19: case 0x1A: case 0x1B: set(Mul, Bc, kAcc, true); break;
        case 0x1C: set(Mul, Q, kAcc, true); break;
        case 0x1D: set(Abs, Vec, static_cast<int>(ft), false); break;
        case 0x1E: set(Mul, I, kAcc, true); break;
        case 0x1F: set(Clip, Vec, -1, false); break;
        case 0x20: set(Add, Q, kAcc, true); break;
        case 0x21: set(Madd, Q, kAcc, true); break;
        case 0x22: set(Add, I, kAcc, true); break;
        case 0x23: set(Madd, I, kAcc, true); break;
        case 0x24: set(Sub, Q, kAcc, true); break;
        case 0x25: set(Msub, Q, kAcc, true); break;
        case 0x26: set(Sub, I, kAcc, true); break;
        case 0x27: set(Msub, I, kAcc, true); break;
        case 0x28: set(Add, Vec, kAcc, true); break;
        case 0x29: set(Madd, Vec, kAcc, true); break;
        case 0x2A: set(Mul, Vec, kAcc, true); break;
        case 0x2C: set(Sub, Vec, kAcc, true); break;
        case 0x2D: set(Msub, Vec, kAcc, true); break;
        case 0x2E: set(Opmula, Vec, kAcc, true); break;
        default: break;
        }
    }
    if (kind == Nop) return u;
    if (kind == Clip) {
        u.pre = std::format("const std::uint32_t uclip = clip_value(r, r.vf[{}], r.vf[{}].w[3]); ", fs, ft);
        u.post = "r.clip = uclip; fl.set_clip(uclip, fl.now()); ";
        return u;
    }
    unsigned d = dest;
    if (kind == Opmula || kind == Opmsub) d = 0xE;
    if (d == 0 || (target == 0 && !(flags && flags_live))) return u;
    const auto b = [&](int i) -> std::string {
        switch (src) {
        case Vec: return vf(ft, i);
        case Bc: return vf(ft, static_cast<int>(bc));
        case Q: return "r.q";
        default: return "r.i";
        }
    };
    const std::string dst = target == kAcc ? "r.acc" : std::format("r.vf[{}]", target);
    const bool cross = g_fast && (kind == Opmula || kind == Opmsub);
    const bool vector = cross || kind == Add || kind == Sub || kind == Mul || kind == Madd || kind == Msub || kind == Max || kind == Min || kind == Abs || kind == Ftoi || kind == Itof;
    const bool arithmetic = cross || kind == Add || kind == Sub || kind == Mul || kind == Madd || kind == Msub;
    if (target != 0) {
        u.target = target;
        u.mask = d;
        u.normalized = vector && arithmetic;
    }
    if (arithmetic) {
        const auto operand = [&](unsigned reg) -> std::string {
            if (!reg) return vreg(0);
            u.shadow_reads.push_back(static_cast<int>(reg));
            return shadow(static_cast<int>(reg));
        };
        std::string nb;
        switch (src) {
        case Vec: nb = operand(ft); break;
        case Bc:
            if (ft) u.shadow_reads.push_back(static_cast<int>(ft));
            nb = ft ? std::format("vsplat(n{}[{}])", ft, bc) : std::format("vsplat({})", vf(0, static_cast<int>(bc)));
            break;
        case Q: nb = "vfix(vsplat(r.q))"; break;
        default: nb = "vfix(vsplat(r.i))"; break;
        }
        const std::string ns = operand(fs);
        if (kind == Madd || kind == Msub || kind == Opmsub) u.shadow_reads.push_back(kAcc);
        switch (kind) {
        case Add: u.pre += std::format("const v4u uv = vaddn({}, {}); ", ns, nb); break;
        case Sub: u.pre += std::format("const v4u uv = vsubn({}, {}); ", ns, nb); break;
        case Mul: u.pre += std::format("const v4u uv = vmuln({}, {}); ", ns, nb); break;
        case Opmula: u.pre += std::format("const v4u uv = vmuln({}); ", crossed(ns, nb)); break;
        case Opmsub: u.pre += std::format("const v4u uv = vmsubn(nacc, {}); ", crossed(ns, nb)); break;
        case Madd: u.pre += std::format("const v4u uv = vmaddn(nacc, {}, {}); ", ns, nb); break;
        default: u.pre += std::format("const v4u uv = vmsubn(nacc, {}, {}); ", ns, nb); break;
        }
    }
    if (vector) {
        std::string vb;
        switch (src) {
        case Vec: vb = vreg(ft); break;
        case Bc: vb = std::format("vsplat({})", vf(ft, static_cast<int>(bc))); break;
        case Q: vb = "vsplat(r.q)"; break;
        default: vb = "vsplat(r.i)"; break;
        }
        const std::string vs = vreg(fs);
        std::string e;
        switch (kind) {
        case Max: e = std::format("vmax({}, {})", vs, vb); break;
        case Min: e = std::format("vmin({}, {})", vs, vb); break;
        case Abs: e = std::format("vabs({})", vs); break;
        case Ftoi: e = std::format("vftoi({}, {})", vs, frac); break;
        case Itof: e = std::format("vitof({}, {})", vs, frac); break;
        default: break;
        }
        if (!e.empty()) u.pre += std::format("const v4u uv = {}; ", e);
        if (target == 0) {
            u.post = fon(vset("uv", d));
            u.sets_flags = true;
            return u;
        }
        if (d == 0xF) u.post += std::format("vstore({}, uv); ", dst);
        else u.post += std::format("vstore({0}, vsel(vload({0}), uv, {1})); ", dst, lane_mask(d));
        u.sets_flags = flags;
        // vflags tests the result still in uv: the same bits as flags() on the stored dest lanes
        if (flags && flags_live) u.post += fon(vset("uv", d));
        return u;
    }
    for (int i = 0; i < 4; ++i) {
        if (!lane(d, i)) continue;
        std::string e;
        switch (kind) {
        case Add: e = std::format("add({}, {})", vf(fs, i), b(i)); break;
        case Sub: e = std::format("sub({}, {})", vf(fs, i), b(i)); break;
        case Mul: e = std::format("mul({}, {})", vf(fs, i), b(i)); break;
        case Madd: e = std::format("madd(r.acc.w[{}], {}, {})", i, vf(fs, i), b(i)); break;
        case Msub: e = std::format("msub(r.acc.w[{}], {}, {})", i, vf(fs, i), b(i)); break;
        case Max: e = std::format("max({}, {})", vf(fs, i), b(i)); break;
        case Min: e = std::format("min({}, {})", vf(fs, i), b(i)); break;
        case Abs: e = std::format("({} & 0x7FFFFFFFu)", vf(fs, i)); break;
        case Ftoi: e = std::format("fp::to_fixed({}, {})", vf(fs, i), frac); break;
        case Itof: e = std::format("fp::from_fixed(r.vf[{}].sw[{}], {})", fs, i, frac); break;
        case Opmula: {
            static const int a[3] = {1, 2, 0}, c[3] = {2, 0, 1};
            e = std::format("mul({}, {})", vf(fs, a[i]), vf(ft, c[i]));
            break;
        }
        case Opmsub: {
            static const int a[3] = {1, 2, 0}, c[3] = {2, 0, 1};
            e = std::format("msub(r.acc.w[{}], {}, {})", i, vf(fs, a[i]), vf(ft, c[i]));
            break;
        }
        default: break;
        }
        u.pre += std::format("const std::uint32_t u{} = {}; ", kLane[i], e);
    }
    if (target == 0) {
        std::string post = "{ Reg128 uf{}; ";
        for (int i = 0; i < 4; ++i)
            if (lane(d, i)) post += std::format("uf.w[{}] = u{}; ", i, kLane[i]);
        post += lazy ? vset("vload(uf)", d) + "} " : std::format("flags(r, uf, {}u); fl.set_mac(r.mac, r.status); }} ", d);
        u.post = fon(post);
        u.sets_flags = true;
        return u;
    }
    {  // F7.4 (0010): one 16-byte blend, not 4-byte stores the shadow's vector load reads back at once
        std::string v = "v4u{";
        for (int i = 0; i < 4; ++i) v += std::string(i ? ", " : "") + (lane(d, i) ? std::format("u{}", kLane[i]) : std::string("0u"));
        u.post += std::format("vstore({0}, vsel(vload({0}), {1}}}, {2})); ", dst, v, lane_mask(d));
    }
    u.sets_flags = flags;
    if (flags && flags_live) u.post += fon(lazy ? vset(std::format("vload({})", dst), d) : std::format("flags(r, {}, {}u); fl.set_mac(r.mac, r.status); ", dst, d));
    return u;
}

std::string lanes_copy(unsigned dest, const std::string &to, const std::string &from_qword) {
    if (dest == 0xF) return std::format("std::memcpy(&{}, {}, 16); ", to, from_qword);
    // F7.4 (0010): one 16-byte load and a blend, never 4-byte stores into the register that a vector load reads back
    // at once (a store that cannot be forwarded to the wider load stalls)
    return std::format("{{ v4u t; std::memcpy(&t, {}, 16); vstore({}, vsel(vload({}), t, {})); }} ", from_qword, to, to, lane_mask(dest));
}

std::string lanes_store(unsigned dest, const std::string &qword_expr, const std::string &from) {
    if (dest == 0xF) return std::format("std::memcpy({}, &{}, 16); ", qword_expr, from);
    // F7.4 (0010): read-modify-write of the whole qword (the qword is 16-byte aligned inside VU memory)
    return std::format("{{ v4u t; std::memcpy(&t, {0}, 16); t = vsel(t, vload({1}), {2}); std::memcpy({0}, &t, 16); }} ", qword_expr, from, lane_mask(dest));
}

struct Lower {
    std::string code;
    // Runs after the upper instruction of the pair has committed its flags (FSSET)
    std::string after_upper;
    int writes = -1;
    bool reads_flags = false, reads_status = false;
    bool branch = false, jump = false;
    std::uint32_t target = 0;
    bool supported = true;
};

// Cycles from an EFU instruction until P holds its result. Until then MFP reads the previous one, and games pipeline their loops around it: Dragon
// Quest VIII starts the sine of the next leaf before it reads the sine of this one.
unsigned efu_latency(unsigned index) {
    switch (index) {
    case 0x70: return 11;  // ESADD
    case 0x71: case 0x72: case 0x79: return 18;  // ERSADD, ELENG, ERSQRT
    case 0x73: return 24;  // ERLENG
    case 0x76: case 0x78: case 0x7A: return 12;  // ESUM, ESQRT, ERCPR
    case 0x7C: return 29;  // ESIN
    case 0x7E: return 44;  // EEXP
    default: return 54;  // EATAN, EATANxy, EATANxz
    }
}

// An EFU instruction waits for the one before it, and WAITP for the one under way. t counts issue slots and the waits for operands.
constexpr const char *kEfuPipe = R"(namespace {
struct EfuPipe {
    std::uint32_t t = 0, ready = 0, value = 0, before = 0;
    bool pending = false;
    PS2_VU_INLINE void wait(Vu0Regs &r) {
        if (!pending) return;
        if (static_cast<std::int32_t>(ready - t) > 0) t = ready;
        r.p = value, pending = false;
    }
    PS2_VU_INLINE void sync(Vu0Regs &r) {
        if (pending && static_cast<std::int32_t>(t - ready) >= 0) r.p = value, pending = false;
    }
    PS2_VU_INLINE void issue(Vu0Regs &r) { wait(r), before = r.p; }
    PS2_VU_INLINE void hold(Vu0Regs &r, std::uint32_t latency) { value = r.p, r.p = before, ready = t + latency, pending = true; }
};
}

)";

Lower lower(std::uint32_t w, std::uint32_t pc) {
    Lower l;
    const unsigned dest = (w >> 21) & 15u, it = (w >> 16) & 15u, is = (w >> 11) & 15u, id = (w >> 6) & 15u;
    const unsigned ft = (w >> 16) & 31u, fs = (w >> 11) & 31u;
    const std::int32_t imm11 = static_cast<std::int32_t>(w << 21) >> 21;
    std::string &c = l.code;
    if ((w >> 25) == 0x40u) {
        const unsigned funct = w & 63u;
        if (funct < 0x3C) {
            switch (funct) {
            case 0x30: c = std::format("set_vi(r, {}, r.vi[{}] + r.vi[{}]); ", id, is, it); break;
            case 0x31: c = std::format("set_vi(r, {}, r.vi[{}] - r.vi[{}]); ", id, is, it); break;
            case 0x32: c = std::format("set_vi(r, {}, r.vi[{}] + {}u); ", it, is, static_cast<std::uint32_t>(static_cast<std::int32_t>(((w >> 6) & 31u) << 27) >> 27)); break;
            case 0x34: c = std::format("set_vi(r, {}, r.vi[{}] & r.vi[{}]); ", id, is, it); break;
            case 0x35: c = std::format("set_vi(r, {}, r.vi[{}] | r.vi[{}]); ", id, is, it); break;
            default: l.supported = false; break;
            }
            return l;
        }
        const unsigned index = ((w >> 6) & 31u) * 4u + (funct & 3u);
        const unsigned fsf = (w >> 21) & 3u, ftf = (w >> 23) & 3u;
        switch (index) {
        case 0x30:
            if (ft) l.writes = static_cast<int>(ft);
            if (ft) c = std::format("vstore(r.vf[{0}], vsel(vload(r.vf[{0}]), vload(r.vf[{1}]), {2})); ", ft, fs, lane_mask(dest));
            break;
        case 0x31:
            if (ft) l.writes = static_cast<int>(ft);
            if (ft) {
                c = std::format("{{ const v4u m = vload(r.vf[{}]); ", fs);
                c += std::format("vstore(r.vf[{0}], vsel(vload(r.vf[{0}]), __builtin_shufflevector(m, m, 1, 2, 3, 0), {1})); }} ", ft, lane_mask(dest));
            }
            break;
        case 0x34:
            if (ft) l.writes = static_cast<int>(ft);
            c = std::format("{{ const std::uint8_t *q = qword(mem, r.vi[{}]); ", is);
            if (ft) c += lanes_copy(dest, std::format("r.vf[{}]", ft), "q");
            c += std::format("set_vi(r, {}, r.vi[{}] + 1u); }} ", is, is);
            break;
        case 0x35:
            c = std::format("{{ std::uint8_t *q = qword(mem, r.vi[{}]); KEEP(q); ", it) + lanes_store(dest, "q", std::format("r.vf[{}]", fs)) +
                std::format("set_vi(r, {}, r.vi[{}] + 1u); }} ", it, it);
            break;
        case 0x36:
            if (ft) l.writes = static_cast<int>(ft);
            c = std::format("{{ set_vi(r, {}, r.vi[{}] - 1u); const std::uint8_t *q = qword(mem, r.vi[{}]); ", is, is, is);
            if (ft) c += lanes_copy(dest, std::format("r.vf[{}]", ft), "q");
            c += "} ";
            break;
        case 0x37:
            c = std::format("{{ set_vi(r, {}, r.vi[{}] - 1u); std::uint8_t *q = qword(mem, r.vi[{}]); KEEP(q); ", it, it, it) +
                lanes_store(dest, "q", std::format("r.vf[{}]", fs)) + "} ";
            break;
        case 0x38: c = std::format("{{ const std::uint32_t qb = fl.begin_q(r); vu::div(r, r.vf[{}].w[{}], r.vf[{}].w[{}]); fl.end_q(r, qb, 7u); }} ", fs, fsf, ft, ftf); break;
        case 0x39: c = std::format("{{ const std::uint32_t qb = fl.begin_q(r); vu::sqrt(r, r.vf[{}].w[{}]); fl.end_q(r, qb, 7u); }} ", ft, ftf); break;
        case 0x3A: c = std::format("{{ const std::uint32_t qb = fl.begin_q(r); vu::rsqrt(r, r.vf[{}].w[{}], r.vf[{}].w[{}]); fl.end_q(r, qb, 13u); }} ", fs, fsf, ft, ftf); break;
        case 0x3B: c = "fl.flush_q(r); "; break;
        case 0x3C: c = std::format("set_vi(r, {}, r.vf[{}].w[{}]); ", it, fs, fsf); break;
        case 0x3D:
            if (ft) l.writes = static_cast<int>(ft);
            if (ft) {
                c = std::format("{{ const std::uint32_t v = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(r.vi[{}]))); ", is);
                c += std::format("vstore(r.vf[{0}], vsel(vload(r.vf[{0}]), vsplat(v), {1})); }} ", ft, lane_mask(dest));
            }
            break;
        case 0x3E:
            for (int i = 0; i < 4; ++i)
                if (lane(dest, i)) {
                    c = std::format("{{ std::uint16_t v; std::memcpy(&v, qword(mem, r.vi[{}]) + {}, 2); set_vi(r, {}, v); }} ", is, i * 4, it);
                    break;
                }
            break;
        case 0x3F:
            c = std::format("{{ std::uint8_t *q = qword(mem, r.vi[{}]); KEEP(q); const std::uint32_t v = r.vi[{}]; ", is, it);
            for (int i = 0; i < 4; ++i) if (lane(dest, i)) c += std::format("std::memcpy(q + {}, &v, 4); ", i * 4);
            c += "} ";
            break;
        case 0x40:
            if (ft) l.writes = static_cast<int>(ft);
            c = "r.r = vu::rand_next(r.r); ";
            if (ft) c += std::format("vstore(r.vf[{0}], vsel(vload(r.vf[{0}]), vsplat(r.r | fp::kOne), {1})); ", ft, lane_mask(dest));
            break;
        case 0x41:
            if (ft) l.writes = static_cast<int>(ft);
            if (ft) c += std::format("vstore(r.vf[{0}], vsel(vload(r.vf[{0}]), vsplat((r.r & 0x7FFFFFu) | fp::kOne), {1})); ", ft, lane_mask(dest));
            break;
        case 0x42: c = std::format("r.r = r.vf[{}].w[{}] & 0x7FFFFFu; ", fs, fsf); break;
        case 0x43: c = std::format("r.r = (r.r ^ r.vf[{}].w[{}]) & 0x7FFFFFu; ", fs, fsf); break;
        case 0x64:
            if (ft) l.writes = static_cast<int>(ft);
            if (ft) c += std::format("vstore(r.vf[{0}], vsel(vload(r.vf[{0}]), vsplat(r.p), {1})); ", ft, lane_mask(dest));
            c = "ep.sync(r); " + c;
            break;
        case 0x68: c = std::format("set_vi(r, {}, vu::top(1)); ", it); break;
        case 0x69: c = std::format("set_vi(r, {}, vu::itop(1)); ", it); break;
        case 0x6C: c = std::format("vu::kick(1, r.vi[{}]); ", is); break;
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x78: case 0x79: case 0x7A: case 0x7C: case 0x7D: case 0x7E:
            c = std::format("ep.issue(r); efu(r, {}u, {}u, {}u); ep.hold(r, {}u); ", index, fs, fsf, efu_latency(index));
            break;
        case 0x7B: c = "ep.wait(r); "; break;
        default: l.supported = false; break;
        }
        return l;
    }
    const std::uint32_t imm15 = ((w >> 10) & 0x7800u) | (w & 0x7FFu);
    const std::uint32_t imm12 = ((w >> 10) & 0x800u) | (w & 0x7FFu);
    const std::uint32_t target = (pc + 8u + static_cast<std::uint32_t>(imm11) * 8u) & kMask;
    switch (w >> 25) {
    case 0x00:
        if (ft) l.writes = static_cast<int>(ft);
        c = std::format("{{ const std::uint8_t *q = qword(mem, r.vi[{}] + {}u); ", is, static_cast<std::uint32_t>(imm11));
        if (ft) c += lanes_copy(dest, std::format("r.vf[{}]", ft), "q");
        c += "} ";
        break;
    case 0x01:
        c = std::format("{{ std::uint8_t *q = qword(mem, r.vi[{}] + {}u); KEEP(q); ", it, static_cast<std::uint32_t>(imm11)) + lanes_store(dest, "q", std::format("r.vf[{}]", fs)) + "} ";
        break;
    case 0x04:
        for (int i = 0; i < 4; ++i)
            if (lane(dest, i)) {
                c = std::format("{{ std::uint16_t v; std::memcpy(&v, qword(mem, r.vi[{}] + {}u) + {}, 2); set_vi(r, {}, v); }} ", is, static_cast<std::uint32_t>(imm11), i * 4, it);
                break;
            }
        break;
    case 0x05:
        c = std::format("{{ std::uint8_t *q = qword(mem, r.vi[{}] + {}u); KEEP(q); const std::uint32_t v = r.vi[{}]; ", is, static_cast<std::uint32_t>(imm11), it);
        for (int i = 0; i < 4; ++i) if (lane(dest, i)) c += std::format("std::memcpy(q + {}, &v, 4); ", i * 4);
        c += "} ";
        break;
    case 0x08: c = std::format("set_vi(r, {}, r.vi[{}] + {}u); ", it, is, imm15); break;
    case 0x09: c = std::format("set_vi(r, {}, r.vi[{}] - {}u); ", it, is, imm15); break;
    case 0x10: c = std::format("set_vi(r, 1, (fl.clip() & 0xFFFFFFu) == {}u ? 1u : 0u); ", w & 0xFFFFFFu); break;
    case 0x11: c = std::format("r.clip = {}u; fl.set_clip(r.clip, fl.now() - 4u); ", w & 0xFFFFFFu); break;
    case 0x12: c = std::format("set_vi(r, 1, (fl.clip() & {}u) ? 1u : 0u); ", w & 0xFFFFFFu); break;
    case 0x13: c = std::format("set_vi(r, 1, ((fl.clip() | {}u) & 0xFFFFFFu) == 0xFFFFFFu ? 1u : 0u); ", w & 0xFFFFFFu); break;
    case 0x14: c = std::format("set_vi(r, {}, (fl.status() & 0xFFFu) == {}u ? 1u : 0u); ", it, imm12); l.reads_flags = l.reads_status = true; break;
    case 0x15: l.after_upper = std::format("r.status = (r.status & 0x3Fu) | {}u; fl.force_mac(r.mac, r.status); ", imm12 & 0xFC0u); l.reads_flags = l.reads_status = true; break;
    case 0x16: c = std::format("set_vi(r, {}, fl.status() & {}u); ", it, imm12); l.reads_flags = l.reads_status = true; break;
    case 0x17: c = std::format("set_vi(r, {}, (fl.status() & 0xFFFu) | {}u); ", it, imm12); l.reads_flags = l.reads_status = true; break;
    case 0x18: c = std::format("set_vi(r, {}, (fl.mac() & 0xFFFFu) == r.vi[{}] ? 1u : 0u); ", it, is); l.reads_flags = true; break;
    case 0x1A: c = std::format("set_vi(r, {}, fl.mac() & r.vi[{}]); ", it, is); l.reads_flags = true; break;
    case 0x1B: c = std::format("set_vi(r, {}, (fl.mac() & 0xFFFFu) | r.vi[{}]); ", it, is); l.reads_flags = true; break;
    case 0x1C: c = std::format("set_vi(r, {}, fl.clip() & 0xFFFu); ", it); break;
    case 0x20: c = "pend = true; "; l.branch = true; l.target = target; break;
    case 0x21: c = std::format("set_vi(r, {}, {}u); pend = true; ", it, (pc + 16u) / 8u); l.branch = true; l.target = target; break;
    case 0x24: c = std::format("jpc = (static_cast<std::uint32_t>(r.vi[{}]) * 8u) & {}u; pendj = true; ", is, kMask); l.jump = true; break;
    case 0x25: c = std::format("jpc = (static_cast<std::uint32_t>(r.vi[{}]) * 8u) & {}u; set_vi(r, {}, {}u); pendj = true; ", is, kMask, it, (pc + 16u) / 8u); l.jump = true; break;
    case 0x28: c = std::format("pend = r.vi[{}] == r.vi[{}]; ", is, it); l.branch = true; l.target = target; break;
    case 0x29: c = std::format("pend = r.vi[{}] != r.vi[{}]; ", is, it); l.branch = true; l.target = target; break;
    case 0x2C: c = std::format("pend = static_cast<std::int16_t>(r.vi[{}]) < 0; ", is); l.branch = true; l.target = target; break;
    case 0x2D: c = std::format("pend = static_cast<std::int16_t>(r.vi[{}]) > 0; ", is); l.branch = true; l.target = target; break;
    case 0x2E: c = std::format("pend = static_cast<std::int16_t>(r.vi[{}]) <= 0; ", is); l.branch = true; l.target = target; break;
    case 0x2F: c = std::format("pend = static_cast<std::int16_t>(r.vi[{}]) >= 0; ", is); l.branch = true; l.target = target; break;
    default: l.supported = false; break;
    }
    return l;
}

bool upper_sets_flags(std::uint32_t hi) { return upper(hi, true).sets_flags; }

void replace_all(std::string &s, const std::string &from, const std::string &to) {
    for (std::size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size())) s.replace(at, from.size(), to);
}

std::size_t occurrences(const std::string &s, const std::string &what) {
    std::size_t n = 0;
    for (std::size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + what.size())) ++n;
    return n;
}

// The program works on local copies of the registers it uses and writes back the ones it changed where it leaves: at
// its end or into another program. Kept in r, every access would be a memory access, since nothing tells the compiler
// that VU memory does not overlap them. An XGKICK only reads VU memory. `out` is the caller's register file.
std::string local_registers(std::string o) {
    std::string declare, sync;
    replace_all(o, "set_vi(r, 0, ", "drop_vi(");
    replace_all(o, "r.vi[0]", "0u");
    for (int n = 1; n < 16; ++n) {
        const std::string set = std::format("set_vi(r, {}, ", n), get = std::format("r.vi[{}]", n);
        const bool written = o.find(set) != std::string::npos;
        if (!written && o.find(get) == std::string::npos) continue;
        replace_all(o, set, std::format("set_vi(i{}, ", n));
        replace_all(o, get, std::format("i{}", n));
        declare += std::format("    std::uint16_t i{} = out.vi[{}];\n", n, n);
        if (written) sync += std::format("out.vi[{}] = i{}; ", n, n);
    }
    for (int n = 0; n <= kAcc; ++n) {
        const std::string from = raw(n), local = n == kAcc ? "facc" : std::format("f{}", n), home = "out" + from.substr(1);
        // efu() is the one helper that takes a vector register by number.
        if (n < kAcc)
            for (int index = 0x70; index < 0x80; ++index) {
                const std::string call = std::format("efu(r, {}u, {}u, ", index, n);
                replace_all(o, call, std::format("{} = {}; ", from, local) + call);
            }
        const std::string keep = std::format("{} = {}; ", from, local);
        if (o.find(from) == std::string::npos) continue;
        // Only a register that nothing but vload() touches is known to be unchanged.
        const bool written = occurrences(o, from) != occurrences(o, "vload(" + from + ")");
        replace_all(o, keep, std::format("@{}@", n));
        replace_all(o, from, local);
        replace_all(o, std::format("@{}@", n), keep);
        declare += std::format("    Reg128 {} = {};\n", local, home);
        if (written) sync += std::format("{} = {}; ", home, local);
    }
    for (const char *name : {"q", "p", "i", "r", "mac", "status", "clip"}) {
        declare += std::format("    r.{} = out.{};\n", name, name);
        sync += std::format("out.{} = r.{}; ", name, name);
    }
    // The register file has to be read before anything copies it.
    const std::size_t pipe = o.find("    FlagPipe fl;\n");
    o.insert(pipe, "    Vu0Regs r;\n" + declare);
    replace_all(o, "(Vu0Regs &r, std::uint8_t *mem)", "(Vu0Regs &out, std::uint8_t *mem)");
    replace_all(o, "vu::interpret(", sync + "vu::interpret(");
    replace_all(o, "r.tpc = ", sync + "out.tpc = ");
    return o;
}

// Each program is written twice (src/ee/kit/vu1_rapido.hpp, run()). The exact one is the reference. The hopeful one leaves out what almost never
// changes anything, clamping results and accumulating sticky bits already set, and says where it leaves; if the processor reports an overflow or an
// underflow, what it did is undone and the exact one runs. The functions of the EFU go through the C library: exact only.
std::string versions(std::string o, const std::string &name, bool worth) {
    const std::string head = std::format("void {}(Vu0Regs &out, std::uint8_t *mem) {{\n", name);
    replace_all(o, "vu::div(r, ", "divide(r, ");
    std::string exact = o, hopeful = o;
    replace_all(exact, "KEEP(q); ", "");
    if (!worth || o.find("efu(") != std::string::npos) return exact;
    replace_all(exact, head, std::format("static void {}_x(Vu0Regs &out, std::uint8_t *mem) {{\n", name));
    replace_all(exact, "vu::kick(1, ", "exact_kick(");
    replace_all(hopeful, head, std::format("static __attribute__((noinline)) std::int32_t {}_h(Vu0Regs &out, std::uint8_t *mem) {{\n    unsigned kept = 0;\n", name));
    for (const char *op : {"add", "sub", "mul", "madd", "msub"}) replace_all(hopeful, std::format("v{}n(", op), std::format("h{}n(", op));
    replace_all(hopeful, "const bool fon = vu::flags_used(1);", "constexpr bool fon = true;");
    replace_all(hopeful, "LazyFlags lz;", "LastFlags lz;");
    replace_all(hopeful, "KEEP(q); ", "keep(mem, q, kept); ");
    std::string out;
    for (std::size_t at = 0; at < hopeful.size();) {
        const std::size_t end = hopeful.find('\n', at);
        std::string line = hopeful.substr(at, end - at);
        at = end + 1;
        if (const std::size_t k = line.find("vu::kick(1, "); k != std::string::npos) {
            const std::size_t close = line.find("); ", k);
            line = line.substr(0, k) + "if (!hopeful_kick(" + line.substr(k + 12, close - k - 12) + ", kept)) return kSpoiled; " + line.substr(close + 3);
        }
        if (const std::size_t k = line.find("vu::interpret(1, "); k != std::string::npos) {
            const std::size_t close = line.find(");", k);
            line = line.substr(0, k) + "return leave(static_cast<std::int32_t>(" + line.substr(k + 17, close - k - 17) + "), kept);" + line.substr(close + 2);
        }
        replace_all(line, " return; }", " return leave(kEnded, kept); }");
        if (line == "    return;") continue;
        out += line + "\n";
    }
    return exact + out + std::format("void {0}(Vu0Regs &out, std::uint8_t *mem) {{\n    static Luck luck;\n    run(out, mem, luck, &{0}_h, &{0}_x);\n}}\n\n", name);
}

// The integer register a lower instruction's code writes, or -1.
int vi_written(const std::string &code) {
    const std::size_t at = code.find("set_vi(r, ");
    if (at == std::string::npos) return -1;
    return std::atoi(code.c_str() + at + 10);
}

// Which write of the clip flags each reader sees, counted back in program order (0 = the last one), when it is the same on every path into it:
// FlagPipe::clip() decided once here instead of on every read. The same rule: a CLIP counts from four cycles after it (waits included), an FCSET at
// once but dated four cycles back, and the latest date wins. Empty if some reader depends on the path taken.
constexpr int kHistory = 4;
bool resolve_clip(const Program &p, const std::vector<std::uint32_t> &pcs, const std::map<std::uint32_t, std::vector<std::uint32_t>> &preds, std::map<std::uint32_t, int> &slot) {
    enum Write { None, Clip, Set, Both };
    std::map<std::uint32_t, int> writes, wait;
    for (std::uint32_t pc : pcs) {
        const std::uint32_t lo = word(p.code, pc), hi = word(p.code, pc + 4);
        const bool clip = (hi & 0x7FFu) == 0x1FFu, set = !(hi & 0x80000000u) && (lo >> 25) == 0x11u;
        writes[pc] = (clip ? Clip : None) | (set ? Set : None);
        wait[pc] = static_cast<int>(ps2::vu::stall(p.code.data(), kMask, pc));
    }
    const auto before = [&](std::uint32_t pc) {
        const auto it = preds.find(pc);
        return it == preds.end() ? std::vector<std::uint32_t>{} : it->second;
    };
    struct Path {
        std::uint32_t pc;
        int age, count;  // cycles from the reader back to pc (four is as good as more), and writes passed
    };
    // A CLIP less than four cycles before an FCSET stays the later one: with one of those, "the next write back" is not enough past four cycles.
    for (std::uint32_t pc : pcs) {
        if (!(writes[pc] & Set)) continue;
        std::vector<std::pair<std::uint32_t, int>> work{{pc, 0}};
        while (!work.empty()) {
            const auto [at, age] = work.back();
            work.pop_back();
            for (std::uint32_t q : before(at)) {
                const int a = age + 1 + wait[at];
                if (a >= 4) continue;
                if (writes[q] & Clip) return false;
                work.emplace_back(q, a);
            }
        }
    }
    for (std::uint32_t pc : pcs) {
        if (!ps2::vu::reads_clip(word(p.code, pc), word(p.code, pc + 4))) continue;
        int answer = -1;
        unsigned budget = 65536;
        std::set<std::tuple<std::uint32_t, int, int>> seen;
        std::vector<Path> work{{pc, 0, 0}};
        const auto settle = [&](int n) {
            if (answer < 0) answer = n;
            return answer == n && n < kHistory;
        };
        while (!work.empty()) {
            if (!--budget) return false;
            const Path at = work.back();
            work.pop_back();
            if (at.pc == (p.entry & kMask) && !settle(at.count)) return false;
            for (std::uint32_t q : before(at.pc)) {
                Path next{q, std::min(at.age + 1 + wait[at.pc], 4), at.count};
                if (writes[q] != None && (next.age >= 4 || (writes[q] & Set))) {
                    // Either the CLIP is old enough or the FCSET counts at once; and nothing older can be dated later.
                    if ((writes[q] & Clip) && next.age < 4) return false;
                    if (!settle(next.count)) return false;
                    continue;
                }
                if (writes[q] & Clip) ++next.count;
                if (seen.emplace(next.pc, next.age, next.count).second) work.push_back(next);
            }
        }
        if (answer < 0) return false;
        slot[pc] = answer;
    }
    return true;
}

// The same for the MAC flags: a reader sees the last write at least four pairs before it (FlagPipe::mac_slot). `writes` are the ones that enter the
// pipeline, the rest are lazy.
bool resolve_mac(const Program &p, const std::vector<std::uint32_t> &pcs, const std::map<std::uint32_t, std::vector<std::uint32_t>> &preds, const std::set<std::uint32_t> &readers,
                 const std::set<std::uint32_t> &writes, std::map<std::uint32_t, int> &slot) {
    struct Path {
        std::uint32_t pc;
        int age, count;
    };
    for (std::uint32_t pc : pcs) {
        if (!readers.count(pc)) continue;
        int answer = -1;
        unsigned budget = 65536;
        std::set<std::tuple<std::uint32_t, int, int>> seen;
        std::vector<Path> work{{pc, 0, 0}};
        const auto settle = [&](int n) {
            if (answer < 0) answer = n;
            return answer == n && n < kHistory;
        };
        while (!work.empty()) {
            if (!--budget) return false;
            const Path at = work.back();
            work.pop_back();
            if (at.pc == (p.entry & kMask) && !settle(at.count)) return false;
            const auto it = preds.find(at.pc);
            if (it == preds.end()) continue;
            for (std::uint32_t q : it->second) {
                Path next{q, std::min(at.age + 1, 4), at.count};
                if (writes.count(q)) {
                    if (next.age >= 4) {
                        if (!settle(next.count)) return false;
                        continue;
                    }
                    ++next.count;
                }
                if (seen.emplace(next.pc, next.age, next.count).second) work.push_back(next);
            }
        }
        if (answer < 0) return false;
        slot[pc] = answer;
    }
    return true;
}

std::string generate(const Program &p, std::string &name) {
    const std::vector<std::uint32_t> pcs = ps2::vu::reachable(p.code.data(), kMask, p.entry);
    std::set<std::uint32_t> in(pcs.begin(), pcs.end());
    std::map<std::uint32_t, Lower> lowers;
    bool any_status = false, any_flags = false, any_q = false, any_clip = false, any_lazy = false;
    for (std::uint32_t pc : pcs) {
        const std::uint32_t lo = word(p.code, pc), hi = word(p.code, pc + 4);
        Lower l;
        if (!(hi & 0x80000000u)) l = lower(lo, pc);
        if (ps2::vu::branch_in_delay_slot(p.code.data(), kMask, pc)) l.supported = false;
        for (const std::uint32_t latency : {7u, 13u})
            replace_all(l.code, std::format("fl.end_q(r, qb, {}u)", latency), std::format("fl.end_q(r, qb, {}u)", ps2::vu::q_delay(p.code.data(), kMask, pc, latency)));
        any_status = any_status || l.reads_status;
        any_flags = any_flags || l.reads_flags;
        any_q = any_q || l.code.find("fl.end_q(") != std::string::npos;
        any_clip = any_clip || ps2::vu::reads_clip(lo, hi);
        lowers[pc] = l;
    }
    std::map<std::uint32_t, bool> live_in;
    const auto successors = [&](std::uint32_t pc) {
        std::vector<std::int64_t> s{static_cast<std::int64_t>((pc + 8u) & kMask)};
        const std::uint32_t prev = (pc - 8u) & kMask;
        if (in.count(prev)) {
            const Lower &pl = lowers[prev];
            const std::uint32_t phi = word(p.code, prev + 4);
            if (pl.branch) s.push_back(pl.target);
            if (pl.jump || (phi & 0x40000000u)) s.push_back(-1);
        }
        return s;
    };
    for (std::uint32_t pc : pcs) live_in[pc] = false;
    for (bool changed = true; changed;) {
        changed = false;
        for (auto it = pcs.rbegin(); it != pcs.rend(); ++it) {
            const std::uint32_t pc = *it;
            bool out = false;
            for (std::int64_t s : successors(pc)) out = out || s < 0 || !in.count(static_cast<std::uint32_t>(s)) || live_in[static_cast<std::uint32_t>(s)];
            const std::uint32_t hi = word(p.code, pc + 4);
            bool reader_near = false;
            for (std::uint32_t k = 1; k <= 3; ++k) {
                const std::uint32_t q = (pc + 8u * k) & kMask;
                if (in.count(q) && (lowers[q].reads_flags || lowers[q].branch || lowers[q].jump)) reader_near = true;
            }
            const bool kills = upper_sets_flags(hi) && !reader_near;
            const bool v = lowers[pc].reads_flags || (!kills && out);
            if (v != live_in[pc]) {
                live_in[pc] = v;
                changed = true;
            }
        }
    }
    // F7.4: the same analysis with exits not counted as readers: an instruction whose MAC/STATUS no instruction of the
    // program can read (read_live false after it) only matters through the state at an exit, a kick or the next flag
    // access, so it can be accumulated lazily (LazyFlags) instead of entering the flag pipeline.
    std::map<std::uint32_t, bool> read_in;
    for (std::uint32_t pc : pcs) read_in[pc] = false;
    for (bool changed = true; changed;) {
        changed = false;
        for (auto it = pcs.rbegin(); it != pcs.rend(); ++it) {
            const std::uint32_t pc = *it;
            bool out = false;
            for (std::int64_t s : successors(pc)) out = out || (s >= 0 && in.count(static_cast<std::uint32_t>(s)) && read_in[static_cast<std::uint32_t>(s)]);
            const std::uint32_t hi = word(p.code, pc + 4);
            bool reader_near = false;
            for (std::uint32_t k = 1; k <= 3; ++k) {
                const std::uint32_t q = (pc + 8u * k) & kMask;
                if (in.count(q) && (lowers[q].reads_flags || lowers[q].branch || lowers[q].jump)) reader_near = true;
            }
            const bool kills = upper_sets_flags(hi) && !reader_near;
            const bool v = lowers[pc].reads_flags || (!kills && out);
            if (v != read_in[pc]) {
                read_in[pc] = v;
                changed = true;
            }
        }
    }
    std::map<std::uint32_t, int> def;
    std::map<std::uint32_t, std::vector<std::uint32_t>> preds;
    std::set<std::uint32_t> targets;
    for (std::uint32_t pc : pcs) {
        const std::uint32_t lo = word(p.code, pc), hi = word(p.code, pc + 4);
        def[pc] = (hi & 0x80000000u) || ps2::vu::branch_delay_exempt(lo) ? -1 : vi_written(lowers[pc].code);
        if (lowers[pc].branch) targets.insert(lowers[pc].target & kMask);
        for (std::int64_t s : successors(pc))
            if (s >= 0 && in.count(static_cast<std::uint32_t>(s))) preds[static_cast<std::uint32_t>(s)].push_back(pc);
    }
    std::map<std::uint32_t, int> delay;
    std::set<std::uint32_t> keep_bk, set_bi;
    for (std::uint32_t pc : pcs) {
        if (!lowers[pc].branch) continue;
        const std::uint32_t lo = word(p.code, pc), op = lo >> 25, it = (lo >> 16) & 15u, is = (lo >> 11) & 15u;
        std::uint32_t reads = 0;
        if (op == 0x28 || op == 0x29) reads = (1u << is) | (1u << it);
        else if (op >= 0x2C && op <= 0x2F) reads = 1u << is;
        reads &= ~1u;
        bool hit = false;
        for (std::uint32_t q : preds[pc]) hit = hit || (def[q] > 0 && ((reads >> def[q]) & 1u));
        if (!hit) continue;
        const bool dynamic = pc == (p.entry & kMask) || targets.count(pc) || !in.count((pc - 8u) & kMask);
        delay[pc] = dynamic ? 2 : 1;
        for (std::uint32_t q : preds[pc]) {
            if (def[q] > 0) keep_bk.insert(q);
            if (dynamic) set_bi.insert(q);
        }
    }
    std::map<std::uint32_t, int> clip_slot;
    const bool clip_static = g_fast && any_clip && resolve_clip(p, pcs, preds, clip_slot);
    std::map<std::uint32_t, int> mac_slot;
    std::set<std::uint32_t> mac_readers, mac_writes;
    for (std::uint32_t pc : pcs) {
        if (lowers[pc].code.find("fl.mac()") != std::string::npos) mac_readers.insert(pc);
        bool out_live = false, read_out = false;
        for (std::int64_t s : successors(pc)) {
            const bool inside = s >= 0 && in.count(static_cast<std::uint32_t>(s));
            out_live = out_live || !inside || live_in[static_cast<std::uint32_t>(s)];
            read_out = read_out || (inside && read_in[static_cast<std::uint32_t>(s)]);
        }
        const bool lazy = !any_status && !read_out && !lowers[pc].reads_flags;
        const Upper u = upper(word(p.code, pc + 4), any_status || (any_flags && out_live), true, lazy);
        if (!lazy && u.post.find("fl.set_mac(") != std::string::npos) {
            mac_writes.insert(pc);  // `if (fon)` or not: a program that reads flags is itself code that uses them, so fon holds
        }
    }
    const bool mac_static = g_fast && !mac_readers.empty() && !any_status && resolve_mac(p, pcs, preds, mac_readers, mac_writes, mac_slot);
    std::set<int> shadowed;
    for (std::uint32_t pc : pcs)
        for (int reg : upper(word(p.code, pc + 4), true).shadow_reads) shadowed.insert(reg);
    name = std::format("vu1_{:016X}", p.key);
    std::string o = std::format("void {}(Vu0Regs &r, std::uint8_t *mem) {{\n    FlagPipe fl;\n    fl.start(r);\n    const bool fon = vu::flags_used(1);\n    (void)fon;\n    bool pend = false, pendj = false, ending = false;\n    std::uint32_t jpc = 0;\n    (void)pend;\n    (void)pendj;\n    (void)ending;\n    (void)jpc;\n",
                                name);
    if (!delay.empty()) o += "    std::uint16_t bk = 0, next_bk = 0;\n    unsigned bi = 0;\n    (void)bk;\n    (void)next_bk;\n    (void)bi;\n";
    for (int reg : shadowed) o += std::format("    v4u {} = vfix(vload({}));\n", shadow(reg), raw(reg));
    o += std::format("    goto {};\n", label(p.entry & kMask));
    bool any_efu = false;
    for (std::uint32_t pc : pcs) any_efu = any_efu || lowers[pc].code.find("efu(") != std::string::npos;
    for (std::uint32_t pc : pcs) {
        const std::uint32_t lo = word(p.code, pc), hi = word(p.code, pc + 4);
        bool out_live = false;
        for (std::int64_t s : successors(pc)) out_live = out_live || s < 0 || !in.count(static_cast<std::uint32_t>(s)) || live_in[static_cast<std::uint32_t>(s)];
        bool read_out = false;
        for (std::int64_t s : successors(pc)) read_out = read_out || (s >= 0 && in.count(static_cast<std::uint32_t>(s)) && read_in[static_cast<std::uint32_t>(s)]);
        // a lower instruction that reads flags in the same instruction is no exit from the lazy state either
        const bool lazy = !any_status && !read_out && !lowers[pc].reads_flags;
        const Lower &l = lowers[pc];
        Upper u = upper(hi, any_status ? true : (any_flags && out_live), true, lazy);
        if (mac_static && mac_writes.count(pc)) {
            // vflags(r, x, d); fl.set_mac(...) -> the lazy accumulation, and the MAC of this one in the history
            const std::size_t at = u.post.find("vflags(r, "), end = u.post.find("; ", at);
            const std::string args = u.post.substr(at + 10, end - at - 11);
            replace_all(u.post, "vflags(r, " + args + "); fl.set_mac(r.mac, r.status);", "lz.add(" + args + "); ml.set(mac_bits(" + args + "));");
        }
        std::string body;
        if (u.post.find("lz.add(") != std::string::npos) any_lazy = true;
        // the exact MAC/STATUS before anything that reads, records or sets them (flush() is a no-op when nothing is pending)
        if (((l.reads_flags && !mac_static) || u.post.find("vflags(r") != std::string::npos || u.post.find("flags(r") != std::string::npos || !l.supported))
            body += "lz.flush(r); ";
        if (keep_bk.count(pc)) body += std::format("next_bk = r.vi[{}]; ", def[pc]);
        body += u.pre;
        std::string lcode = l.code;
        if (const auto d = delay.find(pc); d != delay.end()) {
            for (int reg = 1; reg < 16; ++reg) {
                if (d->second == 2) replace_all(lcode, std::format("r.vi[{}]", reg), std::format("(bi == {} ? bk : r.vi[{}])", reg, reg));
                else if (reg == def[(pc - 8u) & kMask]) replace_all(lcode, std::format("r.vi[{}]", reg), "bk");
            }
        }
        if (hi & 0x80000000u) body += std::format("r.i = {}u; ", lo);
        else if (!l.supported) body += std::format("vu::interpret(1, {}u); return; ", pc);
        else body += lcode;
        if (keep_bk.count(pc)) body += "bk = next_bk; ";
        if (set_bi.count(pc)) body += std::format("bi = {}u; ", std::max(def[pc], 0));
        body += u.post;
        if (!(hi & 0x80000000u) && l.supported) body += l.after_upper;
        if (const auto c = clip_slot.find(pc); clip_static && c != clip_slot.end()) replace_all(body, "fl.clip()", std::format("cl.get<{}>()", c->second));
        if (const auto m = mac_slot.find(pc); mac_static && m != mac_slot.end()) replace_all(body, "fl.mac()", std::format("ml.get<{}>()", m->second));
        o += std::format("{}: {{ ++fl.t; ", label(pc));
        if (any_efu) o += std::format("ep.t += {}u; ", 1u + ps2::vu::stall(p.code.data(), kMask, pc));
        // waits count toward the clip flags only
        if (any_clip && !clip_static)
            if (const std::uint32_t wait = ps2::vu::stall(p.code.data(), kMask, pc)) o += std::format("fl.stalls += {}u; ", wait);
        if (any_q && ps2::vu::reads_q(hi)) {
            const ps2::vu::QRead kind = ps2::vu::q_read_kind(p.code.data(), kMask, pc);
            if (kind == ps2::vu::kQNew) o += "fl.flush_q(r); ";
            else if (kind == ps2::vu::kQDynamic) o += "fl.sync_q(r); ";
        }
        o += body;
        const int lower_write = (hi & 0x80000000u) || !l.supported ? -1 : l.writes;
        if (lower_write >= 0 && shadowed.count(lower_write)) o += std::format("{} = vfix(vload({})); ", shadow(lower_write), raw(lower_write));
        if (u.target >= 0 && u.target != lower_write && shadowed.count(u.target)) {
            if (!u.normalized) o += std::format("{} = vfix(vload({})); ", shadow(u.target), raw(u.target));
            else if (u.mask == 0xF) o += std::format("{} = uv; ", shadow(u.target));
            else o += std::format("{0} = vsel({0}, uv, {1}); ", shadow(u.target), lane_mask(u.mask));
        }
        if (hi & 0x40000000u) o += "ending = true; ";
        o += "}\n";
        const std::uint32_t prev = (pc - 8u) & kMask;
        if (in.count(prev)) {
            const Lower &pl = lowers[prev];
            const std::uint32_t phi = word(p.code, prev + 4);
            if (phi & 0x40000000u) {
                const std::string after = std::format("{}u", (pc + 8u) & kMask);
                const std::string tpc = pl.branch ? std::format("pend ? {}u : {}", pl.target & kMask, after) : pl.jump ? "pendj ? jpc : " + after : after;
                o += std::format("    if (ending) {{ r.tpc = {}; return; }}\n", tpc);
            }
            if (pl.branch) o += std::format("    if (pend) {{ pend = false; goto {}; }}\n", label(pl.target));
            if (pl.jump) o += "    if (pendj) { pendj = false; goto dispatch; }\n";
        }
        const std::uint32_t next = (pc + 8u) & kMask;
        if (!in.count(next)) o += std::format("    vu::interpret(1, {}u);\n    return;\n", next);
    }
    o += "dispatch:\n    vu::interpret(1, jpc);\n    return;\n}\n\n";
    if (any_efu) {
        replace_all(o, "vu::interpret(", "ep.wait(r); vu::interpret(");
        replace_all(o, "r.tpc = ", "ep.wait(r); r.tpc = ");
        replace_all(o, "    FlagPipe fl;\n", "    FlagPipe fl;\n    EfuPipe ep;\n");
    } else {
        replace_all(o, "ep.wait(r); ", "");
        replace_all(o, "ep.sync(r); ", "");
    }
    if (any_q) {
        replace_all(o, "vu::interpret(", "fl.flush_q(r); vu::interpret(");
        replace_all(o, "r.tpc = ", "fl.flush_q(r); r.tpc = ");
    }
    if (mac_static) replace_all(o, "    fl.start(r);\n", "    fl.start(r);\n    FlagHistory ml{{r.mac, r.mac, r.mac, r.mac}};\n");
    if (g_fast && (clip_static || !any_clip)) {
        replace_all(o, ", fl.now() - 4u);", ");");
        replace_all(o, ", fl.now());", ");");
        replace_all(o, "fl.set_clip(", clip_static ? "cl.set(" : "(void)(");
        if (clip_static) replace_all(o, "    fl.start(r);\n", "    fl.start(r);\n    FlagHistory cl{{r.clip, r.clip, r.clip, r.clip}};\n");
    }
    if (!any_lazy) replace_all(o, "lz.flush(r); ", "");
    if (any_lazy) {
        replace_all(o, "vu::interpret(", "lz.flush(r); vu::interpret(");
        replace_all(o, "r.tpc = ", "lz.flush(r); r.tpc = ");
        replace_all(o, "vu::kick(", "lz.flush(r); vu::kick(");
        replace_all(o, "    FlagPipe fl;\n", "    FlagPipe fl;\n    LazyFlags lz;\n");
    }
    // Too short to win anything: the check costs more than what it leaves out.
    bool loop = false;
    unsigned sums = 0;
    for (std::uint32_t pc : pcs) {
        loop = loop || (lowers[pc].branch && (lowers[pc].target & kMask) <= pc);
        sums += upper_sets_flags(word(p.code, pc + 4));
    }
    o = local_registers(o);
    if (g_fast) return versions(o, name, loop || sums >= 12);
    replace_all(o, "KEEP(q); ", "");
    return o;
}

void write_all(std::vector<Program> &programs, const fs::path &out_dir) {
    fs::create_directories(out_dir);
    for (const auto &e : fs::directory_iterator(out_dir))
        if (e.path().filename().string().rfind("vu1_", 0) == 0) fs::remove(e.path());
    const std::size_t per_file = 16;
    std::vector<std::string> names;
    for (std::size_t first = 0; first < programs.size(); first += per_file) {
        std::string text = "#include \"ps2/vu_ops.hpp\"\n\nnamespace gen {\n\nusing namespace ps2;\nusing namespace ps2::vuops;\n\n" + std::string(kEfuPipe);
        for (std::size_t i = first; i < std::min(programs.size(), first + per_file); ++i) {
            std::string name;
            text += generate(programs[i], name);
            names.push_back(name);
        }
        text += "}\n";
        std::ofstream(out_dir / std::format("vu1_{:03}.cpp", first / per_file)) << text;
    }
    std::string table = "#include \"ps2/vu_ops.hpp\"\n\nnamespace gen {\n";
    for (const auto &n : names) table += std::format("void {}(ps2::Vu0Regs &r, std::uint8_t *mem);\n", n);
    table += "\nconst ps2::vu::Program kVuPrograms[] = {\n";
    for (std::size_t i = 0; i < programs.size(); ++i) table += std::format("    {{0x{:016X}ull, {}}},\n", programs[i].key, names[i]);
    if (programs.empty()) table += "    {0, nullptr},\n";
    table += std::format("}};\n\n}}\n\nvoid register_generated_vu() {{ ps2::vu::register_programs(gen::kVuPrograms, {}u); }}\n", programs.size());
    std::ofstream(out_dir / "vu1_table.cpp") << table;
}

}

int main(int argc, char **argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: vurecomp <recorded programs dir> <out dir> [<fast out dir>]\n");
        return 1;
    }
    const fs::path in_dir = argv[1];
    std::vector<Program> programs;
    for (const auto &e : fs::directory_iterator(in_dir)) {
        if (e.path().extension() != ".bin") continue;
        unsigned long long key = 0;
        unsigned entry = 0;
        if (std::sscanf(e.path().stem().string().c_str(), "%llx_%x", &key, &entry) != 2) continue;
        std::ifstream f(e.path(), std::ios::binary);
        Program p{key, entry, std::vector<std::uint8_t>(kMask + 1)};
        f.read(reinterpret_cast<char *>(p.code.data()), static_cast<std::streamsize>(p.code.size()));
        const auto pcs = ps2::vu::reachable(p.code.data(), kMask, entry);
        if (ps2::vu::program_key(p.code.data(), pcs, entry) != key) {
            std::fprintf(stderr, "%s: key mismatch, skipped\n", e.path().filename().c_str());
            continue;
        }
        if (ps2::vu::branch_in_delay_slot(p.code.data(), kMask, entry)) continue;
        programs.push_back(std::move(p));
    }
    std::set<std::uint64_t> keys;
    for (const Program &p : programs) keys.insert(p.key);
    const std::size_t recorded = programs.size();
    for (std::size_t i = 0; i < recorded; ++i) {
        std::set<std::uint32_t> targets;
        for (std::uint32_t pc : ps2::vu::reachable(programs[i].code.data(), kMask, programs[i].entry)) {
            const std::uint32_t lo = word(programs[i].code, pc), hi = word(programs[i].code, pc + 4);
            if (hi & 0x80000000u) continue;
            const std::uint32_t op = lo >> 25;
            if (op == 0x21 || op == 0x25) targets.insert((pc + 16u) & kMask);
            if (op == 0x08 && ((lo >> 11) & 15u) == 0) targets.insert(((((lo >> 10) & 0x7800u) | (lo & 0x7FFu)) * 8u) & kMask);
        }
        for (std::uint32_t target : targets) {
            const std::uint64_t key = ps2::vu::program_key(programs[i].code.data(), ps2::vu::reachable(programs[i].code.data(), kMask, target), target);
            if (ps2::vu::branch_in_delay_slot(programs[i].code.data(), kMask, target)) continue;
            if (keys.insert(key).second) programs.push_back(Program{key, target, programs[i].code});
        }
    }
    std::sort(programs.begin(), programs.end(), [](const Program &a, const Program &b) { return a.key < b.key; });
    write_all(programs, argv[2]);
    if (argc > 3) g_fast = true, write_all(programs, argv[3]);
    std::printf("%zu VU1 programs, %zu of them jump targets\n", programs.size(), programs.size() - recorded);
    return 0;
}
