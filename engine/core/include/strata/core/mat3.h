#pragma once

#include <optional>

#include "strata/core/vec2.h"

namespace strata::core {

struct Mat3 {
    float m[3][3] = {{1.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 1.0F}};

    friend constexpr bool operator==(const Mat3&, const Mat3&) = default;
};

constexpr Mat3 mat3_identity() noexcept { return Mat3{}; }

constexpr Mat3 mat3_translation(Vec2 offset) noexcept {
    return Mat3{{{1.0F, 0.0F, offset.x}, {0.0F, 1.0F, offset.y}, {0.0F, 0.0F, 1.0F}}};
}

constexpr Mat3 mat3_scale(Vec2 factors) noexcept {
    return Mat3{{{factors.x, 0.0F, 0.0F}, {0.0F, factors.y, 0.0F}, {0.0F, 0.0F, 1.0F}}};
}

inline Mat3 mat3_rotation(float radians) noexcept {
    const float c = math::cos(radians);
    const float s = math::sin(radians);
    return Mat3{{{c, -s, 0.0F}, {s, c, 0.0F}, {0.0F, 0.0F, 1.0F}}};
}

constexpr Mat3 operator*(const Mat3& a, const Mat3& b) noexcept {
    Mat3 result;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            result.m[row][column] = a.m[row][0] * b.m[0][column] + a.m[row][1] * b.m[1][column] +
                                    a.m[row][2] * b.m[2][column];
        }
    }
    return result;
}

constexpr Mat3 mat3_transposed(const Mat3& a) noexcept {
    Mat3 result;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            result.m[row][column] = a.m[column][row];
        }
    }
    return result;
}

constexpr float mat3_determinant(const Mat3& a) noexcept {
    return a.m[0][0] * (a.m[1][1] * a.m[2][2] - a.m[1][2] * a.m[2][1]) -
           a.m[0][1] * (a.m[1][0] * a.m[2][2] - a.m[1][2] * a.m[2][0]) +
           a.m[0][2] * (a.m[1][0] * a.m[2][1] - a.m[1][1] * a.m[2][0]);
}

constexpr Vec2 transform_point(const Mat3& a, Vec2 point) noexcept {
    return {a.m[0][0] * point.x + a.m[0][1] * point.y + a.m[0][2],
            a.m[1][0] * point.x + a.m[1][1] * point.y + a.m[1][2]};
}

constexpr Vec2 transform_vector(const Mat3& a, Vec2 vector) noexcept {
    return {a.m[0][0] * vector.x + a.m[0][1] * vector.y,
            a.m[1][0] * vector.x + a.m[1][1] * vector.y};
}

std::optional<Mat3> mat3_inverse(const Mat3& a) noexcept;

}
