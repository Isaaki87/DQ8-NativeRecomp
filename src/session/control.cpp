// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "session/control.hpp"

namespace alchemy::session {

void Control::send(Order o) {
    std::lock_guard g(lock_);
    if (phase_ != Phase::parked && phase_ != Phase::paused) return;
    phase_ = Phase::busy, reply_.reset(), failure_.clear(), order_ = std::move(o);
    wake_.notify_all();
}

void Control::resume(bool talk_too) {
    std::lock_guard g(lock_);
    if (phase_ != Phase::paused) return;
    if (talk_too) talk();
    phase_ = Phase::playing, pause_ = false, resume_ = true;
    wake_.notify_all();
}

std::optional<Reply> Control::take_reply() {
    std::lock_guard g(lock_);
    return std::exchange(reply_, std::nullopt);
}

std::string Control::failure() const {
    std::lock_guard g(lock_);
    return failure_;
}

Game Control::game() const {
    std::lock_guard g(lock_);
    return game_;
}

void Control::enter(Phase p, std::string failure) {
    std::lock_guard g(lock_);
    if (p == Phase::playing || p == Phase::menus) pause_ = false;
    if (!failure.empty()) failure_ = std::move(failure);
    phase_ = p;
}

void Control::show(Game g) {
    std::lock_guard l(lock_);
    game_ = std::move(g);
}

std::optional<Order> Control::wait() {
    std::unique_lock g(lock_);
    wake_.wait(g, [this] { return order_ || resume_; });
    resume_ = false;
    return std::exchange(order_, std::nullopt);
}

void Control::reply(Reply r) {
    std::lock_guard g(lock_);
    reply_ = std::move(r);
}

}
