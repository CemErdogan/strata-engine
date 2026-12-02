#pragma once

#include "strata/core/math_functions.h"

namespace strata::core {

inline constexpr float pi = 3.14159265358979323846F;
inline constexpr float tau = 2.0F * pi;
inline constexpr float half_pi = 0.5F * pi;

constexpr float degrees_to_radians(float degrees) noexcept { return degrees * (pi / 180.0F); }

constexpr float radians_to_degrees(float radians) noexcept { return radians * (180.0F / pi); }

float wrap_angle(float radians) noexcept;

float angle_difference(float from, float to) noexcept;

}
