// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "trace/gs_trace.hpp"

#include "gs/gif.hpp"
#include "gs/gs.hpp"
#include "gs_stream/gs_stream_protocol.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace alchemy::trace {
namespace {
namespace proto = gs_stream;
constexpr std::uint32_t kSmode1 = 0x12000010u, kSmode2 = 0x12000020u, kSyncv = 0x12000060u, kCsr = 0x12001000u;
constexpr std::size_t kMaxGif = 1u << 20;

std::uint64_t memory_hash() {  // el mismo que coregs::cpuref::HashLocalMemory
    std::uint64_t h = 1469598103934665603ull;
    const std::uint8_t *m = ps2::gs::memory();
    for (std::size_t i = 0; i < ps2::gs::kMemorySize; i += 8) {
        std::uint64_t w;
        std::memcpy(&w, m + i, 8);
        h = (h ^ w) * 0x100000001B3ull;
    }
    return h;
}

// Paquetes GIF de la instantánea.
struct Packet {
    std::vector<std::uint64_t> q;
    void ad(std::initializer_list<std::pair<std::uint32_t, std::uint64_t>> regs) {
        q.push_back(regs.size() | 0x8000u | (1ull << 60));  // EOP, PACKED, un registro
        q.push_back(0xE);                                   // A+D
        for (const auto &[reg, value] : regs) q.push_back(value), q.push_back(reg);
    }
    // Sube un rectángulo CT32 a la base 0.
    void upload(std::uint32_t bw, std::uint32_t w, std::uint32_t h, const std::vector<std::uint32_t> &pixels) {
        ad({{0x50, std::uint64_t{bw} << 48}, {0x51, 0}, {0x52, w | (std::uint64_t{h} << 32)}, {0x53, 0}});
        for (std::size_t at = 0; at < pixels.size();) {
            const std::size_t qwords = std::min<std::size_t>((pixels.size() - at) / 4, 0x7FFF);
            q.push_back(qwords | 0x8000u | (2ull << 58));  // IMAGE
            q.push_back(0);
            const std::size_t from = q.size();
            q.resize(from + qwords * 2);
            std::memcpy(&q[from], &pixels[at], qwords * 16);
            at += qwords * 4;
        }
    }
};
}

GsTrace::GsTrace(std::string path, std::uint64_t first, std::uint64_t count) : path_(std::move(path)), first_(first), count_(count) {
    if (first_ == 0) open(0);
}
GsTrace::~GsTrace() { close(); }

void GsTrace::open(std::uint64_t first_frame) {
    file_ = std::fopen(path_.c_str(), "wb");
    if (!file_) {
        failed_ = true, state_ = State::done;
        return;
    }
    proto::FileHeader h{};
    std::memcpy(h.magic, proto::kFileMagic, 8);
    h.file_version = proto::kFileVersion;
    h.protocol_major = proto::kVersionMajor;
    h.protocol_minor = proto::kVersionMinor;
    h.header_bytes = sizeof h;
    h.record_header_bytes = sizeof(proto::RecordHeader);
    std::memcpy(h.serial, "SLES-53974", 10);
    h.first_frame = first_frame;
    failed_ |= std::fwrite(&h, sizeof h, 1, file_) != 1;
    bytes_ = sizeof h;
    state_ = State::recording;
}

void GsTrace::close() {
    if (file_ && std::fclose(file_) != 0) failed_ = true;
    file_ = nullptr;
}

void GsTrace::record(std::uint16_t type, const void *head, std::size_t head_bytes, const void *data, std::size_t data_bytes, std::uint16_t flags) {
    const std::uint64_t payload = head_bytes + data_bytes;
    const proto::RecordHeader h{type, flags, static_cast<std::uint32_t>(payload), ++sequence_};
    static const char zero[16] = {};
    const std::size_t pad = static_cast<std::size_t>(proto::align_record(payload) - payload);
    failed_ |= std::fwrite(&h, sizeof h, 1, file_) != 1 || std::fwrite(head, 1, head_bytes, file_) != head_bytes ||
               (data_bytes && std::fwrite(data, 1, data_bytes, file_) != data_bytes) || (pad && std::fwrite(zero, 1, pad, file_) != pad);
    bytes_ += proto::record_size(payload);
}

void GsTrace::gif(int path, const std::uint8_t *data, std::size_t bytes) {
    if (state_ != State::recording) return;
    do {
        const std::size_t part = std::min(bytes, kMaxGif);
        proto::GifPayload p{};
        p.path = static_cast<std::uint8_t>(path);
        p.bytes = static_cast<std::uint32_t>(part);
        record(static_cast<std::uint16_t>(proto::RecordType::gif), &p, sizeof p, data, part, part < bytes ? proto::kRecordFlagMore : 0);
        data += part, bytes -= part;
    } while (bytes);
}

void GsTrace::privileged(std::uint32_t address, std::uint64_t value) {
    address &= ~7u;
    if (address != kCsr) privileged_[address] = value;
    if (state_ != State::recording) return;
    const proto::PrivPayload p{address, 0, value};
    record(static_cast<std::uint16_t>(proto::RecordType::priv), &p, sizeof p);
}

// El juego fija el modo por SetGsCrt, que en la consola programa la BIOS. Mismos valores que usa el anfitrión de Tekken 5.
void GsTrace::set_crt(std::uint32_t interlace, std::uint32_t mode, std::uint32_t field) {
    const auto registers = crt_registers(interlace, mode, field);
    if (registers.empty()) return void(std::fprintf(stderr, "[traza] modo SetGsCrt 0x%X desconocido\n", mode));
    std::fprintf(stderr, "[traza] SetGsCrt entrelazado %u modo 0x%X campo %u\n", interlace, mode, field);
    for (const auto &[address, value] : registers) privileged(address, value);
}

bool GsTrace::read_image(std::uint8_t *, std::uint32_t qwords) {
    if (state_ == State::recording) {
        const proto::ReadFifoPayload p{qwords, 0, ++fifo_request_};
        record(static_cast<std::uint16_t>(proto::RecordType::read_fifo), &p, sizeof p);
    }
    return false;  // responde el rasterizador de referencia del runtime
}

void GsTrace::save(std::vector<std::uint8_t> &out) {
    for (const auto &[address, value] : privileged_) {
        const std::uint64_t pair[2] = {address, value};
        out.insert(out.end(), reinterpret_cast<const std::uint8_t *>(pair), reinterpret_cast<const std::uint8_t *>(pair + 2));
    }
}
void GsTrace::load(const std::vector<std::uint8_t> &data) {
    privileged_.clear();
    std::uint64_t first = 0;
    if (data.size() >= 8) std::memcpy(&first, data.data(), 8);
    if (first < 0x12000000u || first > 0x12001FF8u) {  // un estado hecho con AlchemyGS: los registros, del runtime
        const auto regs = ps2::gs::display_regs();
        privileged_ = crt_registers(1, 3, 0);
        for (const auto &[address, value] : {std::pair{0x12000000u, regs.pmode}, {kSmode2, regs.smode2}, {0x12000070u, regs.dispfb[0]}, {0x12000080u, regs.display[0]}, {0x12000090u, regs.dispfb[1]}, {0x120000A0u, regs.display[1]}})
            privileged_[address] = value;
        return;
    }
    for (std::size_t at = 0; at + 16 <= data.size(); at += 16) {
        std::uint64_t pair[2];
        std::memcpy(pair, &data[at], 16);
        privileged_[static_cast<std::uint32_t>(pair[0])] = pair[1];
    }
}

void GsTrace::vblank(bool odd_field) {
    const std::uint64_t frame = ps2::gs::observed_frame();
    if (state_ == State::recording) {
        proto::VsyncPayload p{};
        p.frame = started_at_ + (first_ ? 1 : 0) + recorded_;  // consecutivos, como exige el formato
        p.field = odd_field ? 0 : 1;  // el campo que se estaba mostrando, no el que empieza
        p.flags = proto::kVsyncFlagFieldValid;
        record(static_cast<std::uint16_t>(proto::RecordType::vsync), &p, sizeof p);
        if (++recorded_ >= count_) state_ = State::done, close();
    } else if (state_ == State::waiting && (immediate_ || frame >= first_) && !ps2::gif::busy(1) && !ps2::gif::busy(2) && !ps2::gif::busy(3)) {
        started_at_ = frame;
        open(frame);
        if (state_ == State::recording) snapshot();
        // El primer VSYNC cierra la instantánea sola: su memoria debe dar snapshot_hash_.
        if (state_ == State::recording) {
            proto::VsyncPayload p{};
            p.frame = frame, p.field = odd_field ? 0 : 1, p.flags = proto::kVsyncFlagFieldValid;
            record(static_cast<std::uint16_t>(proto::RecordType::vsync), &p, sizeof p);
        }
    }
}

std::vector<std::uint64_t> gs_snapshot() {
    const ps2::gs::State &s = ps2::gs::g_state;
    Packet k;
    std::vector<std::uint32_t> clut(256);
    for (std::uint32_t i = 0; i < 256; ++i) clut[(i & ~0x18u) | ((i & 8u) << 1) | ((i & 0x10u) >> 1)] = s.clut[i];
    k.upload(1, 16, 16, clut);
    k.ad({{0x3F, 0}, {0x06, (std::uint64_t{0x13} << 20) | (1ull << 61)}});  // T8, paleta CT32 en 0, CSM1, cargar
    std::vector<std::uint32_t> all(1024 * 1024);
    for (std::uint32_t y = 0; y < 1024; ++y)
        for (std::uint32_t x = 0; x < 1024; ++x) all[y * 1024 + x] = ps2::gs::read_pixel(ps2::gs::PSMCT32, 0, 16, x, y);
    k.upload(16, 1024, 1024, all);
    k.ad({{0x3F, 0}});
    for (std::uint32_t n = 0; n < 2; ++n) {
        const ps2::gs::Context &c = s.ctx[n];
        k.ad({{0x06 + n, c.tex0 & ~(7ull << 61)}, {0x08 + n, c.clamp}, {0x14 + n, c.tex1}, {0x18 + n, c.xyoffset}, {0x34 + n, c.miptbp1}, {0x36 + n, c.miptbp2},
              {0x40 + n, c.scissor}, {0x42 + n, c.alpha}, {0x47 + n, c.test}, {0x4A + n, c.fba}, {0x4C + n, c.frame}, {0x4E + n, c.zbuf}});
    }
    k.ad({{0x1A, s.prmodecont}, {0x1B, s.prmode}, {0x1C, s.texclut}, {0x22, s.scanmsk}, {0x3B, s.texa}, {0x3D, s.fogcol}, {0x44, s.dimx}, {0x45, s.dthe},
          {0x46, s.colclamp}, {0x49, s.pabe}, {0x50, s.bitbltbuf}, {0x51, s.trxpos}, {0x52, s.trxreg}, {0x00, s.prim}, {0x01, s.rgbaq}, {0x02, s.st},
          {0x03, s.uv}, {0x0A, s.fog}});
    return std::move(k.q);
}

std::map<std::uint32_t, std::uint64_t> crt_registers(std::uint32_t interlace, std::uint32_t mode, std::uint32_t field) {
    const bool laced = interlace & 1u;
    std::uint64_t smode1, syncv;
    switch (mode) {
    case 0x02: smode1 = 0x740834504ull, syncv = laced ? 0x00C7800601A01801ull : 0x00C7800601A01802ull; break;  // NTSC
    case 0x03: smode1 = 0x740836504ull, syncv = laced ? 0x00A9000502101401ull : 0x00A9000502101404ull; break;  // PAL
    case 0x50: smode1 = 0x1742890504ull, syncv = 0x00C78C0001E00006ull; break;                                 // 480p
    default: return {};
    }
    return {{kSmode1, smode1}, {kSmode2, mode == 0x50 ? 0 : (interlace & 1u) | ((field & 1u) << 1)}, {kSyncv, syncv}};
}

// Límites conocidos: el búfer CLUT se restaura desde sus 256 primeras entradas, y CBP0/CBP1 no son visibles aquí.
void GsTrace::snapshot() {
    const proto::ResetPayload reset{static_cast<std::uint32_t>(proto::ResetKind::gs_hard), 0, 0};
    record(static_cast<std::uint16_t>(proto::RecordType::reset), &reset, sizeof reset);
    for (const auto &[address, value] : privileged_) {
        const proto::PrivPayload p{address, 0, value};
        record(static_cast<std::uint16_t>(proto::RecordType::priv), &p, sizeof p);
    }
    const std::vector<std::uint64_t> q = gs_snapshot();
    gif(3, reinterpret_cast<const std::uint8_t *>(q.data()), q.size() * 8);
    snapshot_hash_ = memory_hash();
}

}
