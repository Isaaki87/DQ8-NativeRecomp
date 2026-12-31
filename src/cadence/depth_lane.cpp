// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "depth_lane.hpp"
#include "cadence.hpp"

#include "coregs/coregs.h"
#include "gs/gif.hpp"
#include "gs/queue.hpp"
#include "hle/vu1_aparte.hpp"
#include "hw_gs_registers.hpp"
#include "ps2/state.hpp"
#include "ps2/system.hpp"
#include "util/sleep.hpp"
#include "vif.hpp"
#include "vu_micro.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace ps2::gs { extern std::atomic<std::uint32_t> g_downloads; }  // gs.cpp: lo que espera el EE tras pedir una lectura

namespace alchemy::cadence {
namespace {
using namespace ps2::gs;
using Clock = std::chrono::steady_clock;
constexpr int kIdleFields = 12;      // sin leer y se duerme. Con 100, en la ROG Ally X le quitaba a la gráfica energía que no servía para nada
constexpr int kMostRefusals = 8, kRestReads = 30;
constexpr std::size_t kChunk = 64u << 10, kMostUnread = 8u << 20;  // bytes de paquetes entre los dos hilos
constexpr std::size_t kMostQueued = 32u << 20;  // bytes: lo mismo que la cola del juego
double since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }
}

DepthLane::DepthLane(bool ignore_holes) : depth_(ignore_holes) {
    hle::aparte::connect([](void *who, int path, const std::uint8_t *data, std::size_t bytes) { static_cast<DepthLane *>(who)->packet(path, data, bytes); }, this);
    reader_ = std::thread([this] { read_loop(); });
}
DepthLane::~DepthLane() {
    hle::aparte::connect(nullptr, nullptr);
    { std::lock_guard l(lock_); stop_ = true; }
    ready_.notify_one();
    reader_.join();
}

void DepthLane::packet(int path, const std::uint8_t *data, std::size_t bytes) {
    const std::uint64_t head[2] = {static_cast<std::uint64_t>(path), bytes};
    const auto *h = reinterpret_cast<const std::uint8_t *>(head);
    chunk_.insert(chunk_.end(), h, h + sizeof head), chunk_.insert(chunk_.end(), data, data + bytes);
    if (chunk_.size() >= kChunk) send();
}

void DepthLane::send() {
    if (chunk_.empty()) return;
    std::unique_lock l(lock_);
    room_.wait(l, [this] { return queued_ < kMostUnread; });
    queued_ += chunk_.size(), chunks_.push_back(std::move(chunk_)), chunk_ = {};
    if (!empty_.empty()) chunk_ = std::move(empty_.back()), empty_.pop_back();
    ready_.notify_one();
}

void DepthLane::drain() {
    send();
    std::unique_lock l(lock_);
    room_.wait(l, [this] { return chunks_.empty() && !busy_; });
}

void DepthLane::sleep() {
    if (!awake_) return;
    awake_ = false, kept_.clear(), kept_bytes_ = 0;
    const std::uint64_t head[2] = {4, 0};
    const auto *h = reinterpret_cast<const std::uint8_t *>(head);
    chunk_.insert(chunk_.end(), h, h + sizeof head);
    send();
}

void DepthLane::read_loop() {
    util::favour_this_thread();
    std::unique_lock l(lock_);
    for (;;) {
        ready_.wait(l, [this] { return stop_ || !chunks_.empty(); });
        if (chunks_.empty()) return;
        Chunk c = std::move(chunks_.front());
        chunks_.pop_front(), busy_ = true;
        l.unlock();
        for (std::size_t i = 0; i < c.size();) {
            std::uint64_t head[2];
            std::memcpy(head, &c[i], sizeof head), i += sizeof head;
            if (!head[0]) {
                trial_.resize(static_cast<std::size_t>(head[1]));
                const bool good = !depth_.answer(trial_.data(), trial_.size());
                refusals_ = good ? 0 : refusals_ + 1, trusted_ = good;
                continue;
            }
            if (head[0] == 4) { depth_.rest(); continue; }
            depth_.gif(static_cast<int>(head[0]), c.data() + i, static_cast<std::size_t>(head[1]));
            i += static_cast<std::size_t>(head[1]);
        }
        l.lock();
        queued_ -= c.size(), busy_ = false, c.clear();
        if (empty_.size() < 32) empty_.push_back(std::move(c));
        room_.notify_all();
    }
}

bool DepthLane::wants_to_wake() {
    ++report.asleep;
    return rest_ <= 0 || --rest_ <= 0;
}

bool DepthLane::wake(const std::vector<std::uint8_t> &machine, bool path3_masked, const std::vector<std::uint8_t> &registers) {
    coregs::RegisterFile r;
    if (machine.empty() || registers.size() != sizeof r) return ++report.failed_wakes, false;
    std::memcpy(&r, registers.data(), sizeof r);
    drain();
    hle::aparte::sync(machine.data(), machine.size(), ps2::state_version(), path3_masked);
    depth_.begin(r);
    kept_.clear(), kept_bytes_ = 0;
    fields_ = refusals_ = 0, trusted_ = false, ++report.wakes;
    return awake_ = true;
}

void DepthLane::feed(std::uint32_t type, std::uint32_t arg0, std::uint32_t arg1, const std::uint8_t *data, std::uint32_t bytes) {
    if (!awake_) return;
    if (!trusted_) {
        kept_.push_back({type, arg0, arg1, {data, data + bytes}}), kept_bytes_ += bytes;
        if (kept_bytes_ > kMostUnread) catch_up();
        return;
    }
    catch_up();
    run(type, arg0, arg1, data);
}

void DepthLane::catch_up() {
    const auto kept = std::exchange(kept_, {});
    kept_bytes_ = 0;
    for (const auto &m : kept) run(m.type, m.arg0, m.arg1, m.data.data());
}

void DepthLane::run(std::uint32_t type, std::uint32_t arg0, std::uint32_t arg1, const std::uint8_t *data) {
    if (!awake_) return;
    const auto start = Clock::now();
    switch (type) {
    case queue::kVif1: hle::aparte::vif1(data, arg0, arg1); break;
    case queue::kVif1Write: hle::aparte::vif1_write(arg0, arg1); break;
    case queue::kGif: hle::aparte::gif(static_cast<int>(arg0), data, arg1); break;
    case queue::kPath3Idle: hle::aparte::path3_idle(); break;
    case queue::kVuReset: hle::aparte::vu_reset(); break;
    case queue::kVblank: if (++fields_ > kIdleFields) sleep(); return;
    case queue::kPrivileged: {
        std::uint64_t value;
        std::memcpy(&value, data, sizeof value);
        if ((arg0 & ~7u) == 0x12001000u && (value & 0x200u)) sleep();
        return;
    }
    case queue::kSetCrt: case queue::kPresent: return;
    default: return sleep();  // reinicios y estados: se vuelve a empezar en la lectura siguiente
    }
    report.vu_ms += since(start);
}

bool DepthLane::answer(std::uint8_t *out, std::uint32_t qwords) {
    fields_ = 0;
    catch_up(), drain();
    if (!depth_.answer(out, std::size_t{qwords} * 16)) return refusals_ = 0, trusted_ = true;
    ++report.refused, trusted_ = false;
    if (++refusals_ >= kMostRefusals) refusals_ = 0, rest_ = kRestReads, sleep();
    return false;
}

void DepthLane::rehearse(std::uint32_t qwords) {
    fields_ = 0, ++report.rehearsed;
    catch_up();
    if (!awake_) return;
    if (refusals_ >= kMostRefusals) return refusals_ = 0, rest_ = kRestReads, sleep();
    const std::uint64_t head[2] = {0, std::uint64_t{qwords} * 16};
    const auto *h = reinterpret_cast<const std::uint8_t *>(head);
    chunk_.insert(chunk_.end(), h, h + sizeof head);
    send();
}

// El hilo que vacía la cola del juego: le pasa todo, en orden, al que hace las imágenes, y ejecuta aparte la lista exacta. Así una lectura se
// contesta sin ponerse detrás de las imágenes de más, y cada paquete lo interpreta quien lo necesita, una vez.
void Cadence::take_loop() {
    util::favour_this_thread();
    auto &in = queue::vu();
    std::vector<std::uint8_t> mine;
    const auto give = [this](Message m) {
        std::unique_lock l(hand_lock_);
        hand_room_.wait(l, [this] { return handed_bytes_ < kMostQueued; });
        handed_bytes_ += m.data.size(), handed_.push_back(std::move(m));
        hand_ready_.notify_one();
    };
    for (;;) {
        queue::Header h;
        const std::uint8_t *p = nullptr;
        while (in.peek(h, p)) {
            if (h.type == queue::kStop || h.type == queue::kVuFence) {
                // Alguien va a leer o a cambiar la máquina entera: la atiende el otro hilo, con esta cola para él solo.
                lane_->sleep();
                give({h.type, h.arg0, h.arg1, {}});
                std::unique_lock l(hand_lock_);
                hand_back_.wait(l, [this] { return returned_; });
                returned_ = false;
                if (h.type == queue::kStop) return;
                continue;
            }
            if (h.type != queue::kDownload) {
                give({h.type, h.arg0, h.arg1, {p, p + h.bytes}});
                lane_->feed(h.type, h.arg0, h.arg1, p, h.bytes);
                in.pop(h);
                continue;
            }
            const auto start = Clock::now();
            auto &report = lane_->report;
            std::uintptr_t target;
            std::memcpy(&target, p, sizeof target);
            Message m{h.type, h.arg0, 0, {p, p + h.bytes}};
            ++report.asked;
            bool good = false, wake = false;
            const bool rehearse = lane_->awake() && options_.depth == Depth::on && !lane_->trusted();
            if (rehearse) {
            } else if (lane_->awake()) {
                mine.resize(std::size_t{h.arg0} * 16);
                good = lane_->answer(mine.data(), h.arg0);
            } else wake = lane_->wants_to_wake();
            if (good && options_.depth == Depth::on) {
                std::memcpy(reinterpret_cast<void *>(target), mine.data(), mine.size());
                in.pop(h);
                ++report.answered, report.waits.push_back(static_cast<float>(since(start)));
                g_downloads.fetch_add(1), queue::notify(g_downloads);
                continue;
            }
            if (options_.depth == Depth::check) {
                std::lock_guard l(hand_lock_);
                expected_.push_back(good ? mine : std::vector<std::uint8_t>{});
            }
            in.pop(h);
            m.arg1 = wake;
            give(std::move(m));
            if (rehearse) lane_->rehearse(h.arg0);
            if (wake) {
                std::unique_lock l(hand_lock_);
                hand_back_.wait(l, [this] { return returned_; });
                returned_ = false;
                lane_->wake(machine_, masked_, registers_);
            }
        }
        in.wait_for_work(50);
    }
}

// El hilo del VU1 con el atajo puesto. Por lo demás, como vu_loop().
void Cadence::handed_loop() {
    queue::vu_renders() = false;
    queue::role() = queue::Role::Vu;
    std::thread taker([this] { take_loop(); });
    auto &in = queue::vu();
    const auto give_back = [this] {
        { std::lock_guard l(hand_lock_); returned_ = true; }
        hand_back_.notify_one();
    };
    for (;;) {
        Message m;
        {
            std::unique_lock l(hand_lock_);
            hand_ready_.wait(l, [this] { return !handed_.empty(); });
            m = std::move(handed_.front()), handed_.pop_front(), handed_bytes_ -= m.data.size();
        }
        hand_room_.notify_one();
        if (m.type == queue::kStop) {
            settle();
            queue::Header h;
            const std::uint8_t *p;
            in.peek(h, p), in.pop(h);
            give_back();
            return taker.join();
        }
        if (m.type == queue::kVuFence) {
            fence();
            give_back();
            continue;
        }
        handle(m);
    }
}

// Tras la lectura que lo despierta, y antes de cualquier imagen de más: el estado de aquí y, por la cola del render, los registros del GS.
void Cadence::offer() {
    machine_.clear(), registers_.clear();
    masked_ = ps2::gif::read(0x20) & 2u;  // lo que ve el EE, que está parado en la lectura
    // Si PATH3 guarda algo a medias no se puede copiar. Abrirla lo suelta, que es lo que hace overlap() en este mismo punto.
    const auto before = queue::render().messages();
    const auto mask = [](std::uint32_t code) {
        alignas(16) const std::uint32_t w[4] = {code, 0, 0, 0};
        ps2::vif::transfer(1, reinterpret_cast<const std::uint8_t *>(w), 1);
    };
    if (masked_) mask(0x06000000u), mask(0x06008000u);
    if (queue::render().messages() == before) {
        ps2::state::Writer w;
        w.set_version(ps2::state_version());
        ps2::vif::state(w), ps2::vu::state(w);
        machine_ = std::move(w.out);
    }
    mark(0, kRegisters);
}

void Cadence::take_registers() {
    registers_ = host_.renderer()->save_registers();
    { std::lock_guard l(hand_lock_); returned_ = true; }
    hand_back_.notify_one();
}

void Cadence::compare(const std::uint8_t *data, std::uint32_t qwords) {
    std::vector<std::uint8_t> mine;
    {
        std::lock_guard l(hand_lock_);
        if (expected_.empty()) return;
        mine = std::move(expected_.front()), expected_.pop_front();
    }
    if (mine.empty()) return;
    ++(mine.size() == std::size_t{qwords} * 16 && !std::memcmp(mine.data(), data, mine.size()) ? compared_equal_ : compared_wrong_);
}

DepthReport Cadence::depth_report() const {
    if (!lane_) return {};
    DepthReport r = lane_->report;
    r.core = lane_->core();
    r.equal = compared_equal_, r.wrong = compared_wrong_;
    return r;
}

}
