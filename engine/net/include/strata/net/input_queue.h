#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace strata::net {

class InputQueue {
public:
    explicit InputQueue(std::uint64_t initial_command = 0) : initial_command_(initial_command) {}

    bool confirm(std::uint64_t tick, std::uint64_t command);
    std::optional<std::uint64_t> confirmed(std::uint64_t tick) const noexcept;
    std::uint64_t frontier() const noexcept { return frontier_; }
    std::uint64_t predict(std::uint64_t tick) const noexcept;
    std::uint64_t initial_command() const noexcept { return initial_command_; }

private:
    std::uint64_t initial_command_ = 0;
    std::uint64_t frontier_ = 0;
    std::vector<std::uint64_t> commands_;
    std::vector<std::uint8_t> known_;
};

}
