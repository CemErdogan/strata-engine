#include "strata/net/input_queue.h"

#include <cstddef>

namespace strata::net {

bool InputQueue::confirm(std::uint64_t tick, std::uint64_t command) {
    const std::size_t index = static_cast<std::size_t>(tick);
    if (index >= commands_.size()) {
        commands_.resize(index + 1, 0);
        known_.resize(index + 1, 0);
    }
    if (known_[index] != 0) {
        return false;
    }
    commands_[index] = command;
    known_[index] = 1;
    while (frontier_ < known_.size() && known_[static_cast<std::size_t>(frontier_)] != 0) {
        ++frontier_;
    }
    return true;
}

std::optional<std::uint64_t> InputQueue::confirmed(std::uint64_t tick) const noexcept {
    const std::size_t index = static_cast<std::size_t>(tick);
    if (index >= known_.size() || known_[index] == 0) {
        return std::nullopt;
    }
    return commands_[index];
}

std::uint64_t InputQueue::predict(std::uint64_t tick) const noexcept {
    if (const auto known = confirmed(tick)) {
        return *known;
    }
    std::size_t index = static_cast<std::size_t>(tick < known_.size() ? tick : known_.size());
    while (index > 0) {
        --index;
        if (known_[index] != 0) {
            return commands_[index];
        }
    }
    return initial_command_;
}

}
