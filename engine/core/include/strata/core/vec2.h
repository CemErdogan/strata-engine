#pragma once

#include "strata/core/angle.h"
#include "strata/core/math_functions.h"

namespace strata::core {

struct Vec2 {
    float x = 0.0F;
    float y = 0.0F;

    friend constexpr bool operator==(const Vec2&, const Vec2&) = default;
};

constexpr Vec2 operator+(Vec2 a, Vec2 b) noexcept { return {a.x + b.x, a.y + b.y}; }
constexpr Vec2 operator-(Vec2 a, Vec2 b) noexcept { return {a.x - b.x, a.y - b.y}; }
constexpr Vec2 operator-(Vec2 a) noexcept { return {-a.x, -a.y}; }
constexpr Vec2 operator*(Vec2 a, float s) noexcept { return {a.x * s, a.y * s}; }
constexpr Vec2 operator*(float s, Vec2 a) noexcept { return {a.x * s, a.y * s}; }
constexpr Vec2 operator/(Vec2 a, float s) noexcept { return {a.x / s, a.y / s}; }

constexpr Vec2& operator+=(Vec2& a, Vec2 b) noexcept {
    a = a + b;
    return a;
}

constexpr Vec2& operator-=(Vec2& a, Vec2 b) noexcept {
    a = a - b;
    return a;
}

constexpr Vec2& operator*=(Vec2& a, float s) noexcept {
    a = a * s;
    return a;
}

constexpr float dot(Vec2 a, Vec2 b) noexcept { return a.x * b.x + a.y * b.y; }
constexpr float cross(Vec2 a, Vec2 b) noexcept { return a.x * b.y - a.y * b.x; }
constexpr Vec2 perpendicular(Vec2 a) noexcept { return {-a.y, a.x}; }
constexpr float length_squared(Vec2 a) noexcept { return dot(a, a); }
constexpr Vec2 lerp(Vec2 a, Vec2 b, float t) noexcept { return a + (b - a) * t; }

inline float length(Vec2 a) noexcept { return math::sqrt(length_squared(a)); }

inline float distance(Vec2 a, Vec2 b) noexcept { return length(b - a); }

inline Vec2 normalized_or_zero(Vec2 a) noexcept {
    const float squared = length_squared(a);
    if (squared <= 0.0F) {
        return {};
    }
    return a * (1.0F / math::sqrt(squared));
}

inline Vec2 from_angle(float radians) noexcept { return {math::cos(radians), math::sin(radians)}; }

inline float angle_of(Vec2 a) noexcept { return math::atan2(a.y, a.x); }

inline Vec2 rotated(Vec2 a, float radians) noexcept {
    const float c = math::cos(radians);
    const float s = math::sin(radians);
    return {a.x * c - a.y * s, a.x * s + a.y * c};
}

}
