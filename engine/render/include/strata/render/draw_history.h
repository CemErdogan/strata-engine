#pragma once

#include <cstdint>

#include "strata/sim/draw_list.h"

namespace strata::render {

class DrawHistory {
public:
    void push(std::uint64_t tick, std::uint64_t epoch, sim::DrawList& collected);
    void forget_previous() noexcept { previous_valid_ = false; }

    bool has_current() const noexcept { return current_valid_; }
    std::uint64_t current_tick() const noexcept { return current_tick_; }
    std::uint64_t current_epoch() const noexcept { return current_epoch_; }
    const sim::DrawList& current() const noexcept { return current_; }
    const sim::DrawList* previous() const noexcept { return previous_valid_ ? &previous_ : nullptr; }

private:
    sim::DrawList previous_;
    sim::DrawList current_;
    std::uint64_t current_tick_ = 0;
    std::uint64_t current_epoch_ = 0;
    bool current_valid_ = false;
    bool previous_valid_ = false;
};

}
