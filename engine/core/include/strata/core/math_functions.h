#pragma once

namespace strata::core::math {

float sin(float radians) noexcept;
float cos(float radians) noexcept;
float tan(float radians) noexcept;
float asin(float value) noexcept;
float acos(float value) noexcept;
float atan2(float y, float x) noexcept;
float pow(float base, float exponent) noexcept;
float exp(float value) noexcept;
float log(float value) noexcept;

inline float sqrt(float value) noexcept { return __builtin_sqrtf(value); }

inline float floor(float value) noexcept { return __builtin_floorf(value); }

}
