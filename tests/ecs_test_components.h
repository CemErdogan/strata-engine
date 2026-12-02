#pragma once

#include <cstdint>

namespace strata_test {

struct Position {
    float x = 0.0F;
    float y = 0.0F;
};

struct Velocity {
    float x = 0.0F;
    float y = 0.0F;
};

struct Health {
    std::int32_t value = 0;
};

struct Frozen {};

struct Gravity {
    float strength = 0.0F;
};

struct Counter {
    std::uint64_t value = 0;
};

}
