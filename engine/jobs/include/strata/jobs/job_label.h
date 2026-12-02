#pragma once

#include <cstdint>

namespace strata::jobs {

struct JobLabel {
    std::uint32_t id = 0;

    friend constexpr bool operator==(const JobLabel&, const JobLabel&) noexcept = default;
};

}
