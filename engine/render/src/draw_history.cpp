#include "strata/render/draw_history.h"

#include <utility>

namespace strata::render {

void DrawHistory::push(std::uint64_t tick, std::uint64_t epoch, sim::DrawList& collected) {
    const bool continues = current_valid_ && epoch == current_epoch_;
    const bool same_tick = continues && tick == current_tick_;
    const bool next_tick = continues && tick == current_tick_ + 1;
    if (next_tick) {
        std::swap(previous_, current_);
        previous_valid_ = true;
    } else if (!same_tick) {
        previous_valid_ = false;
    }
    std::swap(current_, collected);
    current_tick_ = tick;
    current_epoch_ = epoch;
    current_valid_ = true;
}

}
