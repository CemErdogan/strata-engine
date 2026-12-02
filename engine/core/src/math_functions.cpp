#include "strata/core/math_functions.h"

#include <cmath>

namespace strata::core::math {

float sin(float radians) noexcept { return std::sin(radians); }
float cos(float radians) noexcept { return std::cos(radians); }
float tan(float radians) noexcept { return std::tan(radians); }
float asin(float value) noexcept { return std::asin(value); }
float acos(float value) noexcept { return std::acos(value); }
float atan2(float y, float x) noexcept { return std::atan2(y, x); }
float pow(float base, float exponent) noexcept { return std::pow(base, exponent); }
float exp(float value) noexcept { return std::exp(value); }
float log(float value) noexcept { return std::log(value); }

}
