#pragma once

#include <cstdint>

namespace strata::sim {

struct Color8 {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;
};

}
