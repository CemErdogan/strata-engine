#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "strata/core/aabb.h"
#include "strata/core/angle.h"
#include "strata/core/mat3.h"
#include "strata/core/math_functions.h"
#include "strata/core/vec2.h"

using Catch::Approx;
using namespace strata::core;

TEST_CASE("wrapper functions agree with known values") {
    CHECK(math::sqrt(9.0F) == 3.0F);
    CHECK(math::sqrt(0.0F) == 0.0F);
    CHECK(math::sin(0.0F) == 0.0F);
    CHECK(math::cos(0.0F) == 1.0F);
    CHECK(math::sin(half_pi) == Approx(1.0F));
    CHECK(math::atan2(1.0F, 1.0F) == Approx(pi / 4.0F));
    CHECK(math::pow(2.0F, 10.0F) == Approx(1024.0F));
    CHECK(math::floor(-1.5F) == -2.0F);
    CHECK(math::acos(1.0F) == 0.0F);
}

TEST_CASE("wrapper results match the bit patterns pinned on the development machine") {
    constexpr std::array<float, 12> inputs{0.1F, 0.5F, 1.0F, 1.5F, 2.0F, 2.718281F, 3.14159F, 5.0F, -0.7F, -2.5F, 10.0F, 100.0F};
    for (std::size_t index = 0; index < inputs.size(); ++index) {
        const float x = inputs[index];
        const float magnitude = x < 0.0F ? -x : x;
        {
            constexpr std::array<std::uint32_t, 12> sin_bits{0x3DCC7577U, 0x3EF57744U, 0x3F576AA4U, 0x3F7F5BD5U, 0x3F68C7B7U, 0x3ED25205U, 0x362A2217U, 0xBF757C10U, 0xBF24EB73U, 0xBF193578U, 0xBF0B44F8U, 0xBF01A12EU};
            CHECK(std::bit_cast<std::uint32_t>(math::sin(x)) == sin_bits[index]);
        }
        {
            constexpr std::array<std::uint32_t, 12> cos_bits{0x3F7EB898U, 0x3F60A940U, 0x3F0A5140U, 0x3D90DEAAU, 0xBED51133U, 0xBF69675FU, 0xBF800000U, 0x3E913C2CU, 0x3F43CCB3U, 0xBF4D17BFU, 0xBF56CD64U, 0x3F5CC0EEU};
            CHECK(std::bit_cast<std::uint32_t>(math::cos(x)) == cos_bits[index]);
        }
        {
            constexpr std::array<std::uint32_t, 12> tan_bits{0x3DCD7C44U, 0x3F0BDA7BU, 0x3FC75923U, 0x41619F6AU, 0xC00BD7B1U, 0xBEE6AE8EU, 0xB62A2217U, 0xC0585A5CU, 0xBF57A036U, 0x3F3F3CDAU, 0x3F25FAFAU, 0xBF1653A7U};
            CHECK(std::bit_cast<std::uint32_t>(math::tan(x)) == tan_bits[index]);
        }
        {
            constexpr std::array<std::uint32_t, 12> atan2_bits{0x3D8854E4U, 0x3EA4BC7DU, 0x3F168757U, 0x3F490FDBU, 0x3F6D6338U, 0x3F8884F4U, 0x3F900B18U, 0x3FA3C166U, 0xBEDF8D98U, 0xBF83E363U, 0x3FB60107U, 0x3FC7245FU};
            CHECK(std::bit_cast<std::uint32_t>(math::atan2(x, 1.5F)) == atan2_bits[index]);
        }
        {
            constexpr std::array<std::uint32_t, 12> pow_bits{0x3ED6D88EU, 0x3F800000U, 0x3FFF03C0U, 0x404FEFC6U, 0x4097EE7BU, 0x40E967C3U, 0x410FFBF4U, 0x41911CF4U, 0x3FAE8256U, 0x40CF22E2U, 0x4259CFE1U, 0x451E5468U};
            CHECK(std::bit_cast<std::uint32_t>(math::pow(magnitude + 0.5F, 1.7F)) == pow_bits[index]);
        }
        {
            constexpr std::array<std::uint32_t, 12> exp_bits{0x3F83E5EFU, 0x3F94B6FCU, 0x3FACC82DU, 0x3FC8BE74U, 0x3FE93B31U, 0x4010A844U, 0x40243EC2U, 0x408F69FFU, 0x3F4F8273U, 0x3EF1DA07U, 0x41A0AF2EU, 0x551B824CU};
            CHECK(std::bit_cast<std::uint32_t>(math::exp(x * 0.3F)) == exp_bits[index]);
        }
        {
            constexpr std::array<std::uint32_t, 12> log_bits{0xBF866092U, 0xBE934B11U, 0x3E647FBEU, 0x3F0F42FBU, 0x3F4F991FU, 0x3F8B4307U, 0x3F9C5385U, 0x3FD440D1U, 0xBD5218EEU, 0x3F817C24U, 0x4014F21EU, 0x40937202U};
            CHECK(std::bit_cast<std::uint32_t>(math::log(magnitude + 0.25F)) == log_bits[index]);
        }
        {
            constexpr std::array<std::uint32_t, 12> sqrt_bits{0x3EA1E89BU, 0x3F3504F3U, 0x3F800000U, 0x3F9CC471U, 0x3FB504F3U, 0x3FD3094AU, 0x3FE2DFBFU, 0x400F1BBDU, 0x3F562F5AU, 0x3FCA62C2U, 0x404A62C2U, 0x41200000U};
            CHECK(std::bit_cast<std::uint32_t>(math::sqrt(magnitude)) == sqrt_bits[index]);
        }
    }
}

TEST_CASE("angle helpers") {
    CHECK(degrees_to_radians(180.0F) == Approx(pi));
    CHECK(radians_to_degrees(pi) == Approx(180.0F));
    CHECK(wrap_angle(0.5F) == 0.5F);
    CHECK(wrap_angle(tau + 0.5F) == Approx(0.5F).margin(1e-5));
    CHECK(wrap_angle(-tau - 0.5F) == Approx(-0.5F).margin(1e-5));
    CHECK(wrap_angle(pi) == Approx(-pi));
    CHECK(angle_difference(degrees_to_radians(350.0F), degrees_to_radians(10.0F)) ==
          Approx(degrees_to_radians(20.0F)).margin(1e-5));
    for (int step = -100; step <= 100; ++step) {
        const float wrapped = wrap_angle(static_cast<float>(step) * 0.37F);
        CHECK(wrapped >= -pi);
        CHECK(wrapped < pi);
    }
}

TEST_CASE("Vec2 identities") {
    const Vec2 a{3.0F, 4.0F};
    const Vec2 b{-1.0F, 2.0F};
    CHECK(a + b == Vec2{2.0F, 6.0F});
    CHECK(a - b == Vec2{4.0F, 2.0F});
    CHECK(-a == Vec2{-3.0F, -4.0F});
    CHECK(a * 2.0F == 2.0F * a);
    CHECK(a / 2.0F == Vec2{1.5F, 2.0F});
    CHECK(dot(a, b) == 5.0F);
    CHECK(cross(a, b) == 10.0F);
    CHECK(cross(a, b) == -cross(b, a));
    CHECK(dot(a, perpendicular(a)) == 0.0F);
    CHECK(length(a) == 5.0F);
    CHECK(length_squared(a) == 25.0F);
    CHECK(distance(a, Vec2{0.0F, 0.0F}) == 5.0F);
    CHECK(length(normalized_or_zero(a)) == Approx(1.0F));
    CHECK(normalized_or_zero(Vec2{}) == Vec2{});
    CHECK(lerp(a, b, 0.0F) == a);
    CHECK(lerp(a, b, 1.0F) == b);
    Vec2 accumulated = a;
    accumulated += b;
    accumulated -= b;
    accumulated *= 2.0F;
    CHECK(accumulated == Vec2{6.0F, 8.0F});
}

TEST_CASE("Vec2 rotation and angles") {
    const Vec2 rotated_quarter = rotated(Vec2{1.0F, 0.0F}, half_pi);
    CHECK(rotated_quarter.x == Approx(0.0F).margin(1e-6));
    CHECK(rotated_quarter.y == Approx(1.0F));
    CHECK(angle_of(Vec2{0.0F, 2.0F}) == Approx(half_pi));
    const Vec2 unit = from_angle(0.7F);
    CHECK(length(unit) == Approx(1.0F));
    CHECK(angle_of(unit) == Approx(0.7F));
    CHECK(length(rotated(Vec2{3.0F, 4.0F}, 1.234F)) == Approx(5.0F));
}

TEST_CASE("Mat3 identities") {
    const Mat3 identity = mat3_identity();
    const Mat3 t = mat3_translation({2.0F, -3.0F});
    const Mat3 s = mat3_scale({2.0F, 4.0F});
    const Mat3 r = mat3_rotation(0.6F);
    CHECK(identity * t == t);
    CHECK(t * identity == t);
    CHECK(transform_point(t, Vec2{1.0F, 1.0F}) == Vec2{3.0F, -2.0F});
    CHECK(transform_vector(t, Vec2{1.0F, 1.0F}) == Vec2{1.0F, 1.0F});
    CHECK(transform_point(s, Vec2{1.0F, 1.0F}) == Vec2{2.0F, 4.0F});
    CHECK(mat3_determinant(s) == 8.0F);
    CHECK(mat3_determinant(r) == Approx(1.0F));
    CHECK(mat3_transposed(mat3_transposed(r)) == r);
    const Mat3 composed = t * r * s;
    const Vec2 direct = transform_point(t, transform_point(r, transform_point(s, Vec2{1.5F, -2.0F})));
    const Vec2 via_matrix = transform_point(composed, Vec2{1.5F, -2.0F});
    CHECK(via_matrix.x == Approx(direct.x).margin(1e-5));
    CHECK(via_matrix.y == Approx(direct.y).margin(1e-5));
}

TEST_CASE("Mat3 inverse round trips and rejects singular matrices") {
    const Mat3 m = mat3_translation({5.0F, 1.0F}) * mat3_rotation(0.4F) * mat3_scale({2.0F, 3.0F});
    const auto inverse = mat3_inverse(m);
    REQUIRE(inverse.has_value());
    const Vec2 point{7.0F, -2.0F};
    const Vec2 back = transform_point(*inverse, transform_point(m, point));
    CHECK(back.x == Approx(point.x).margin(1e-4));
    CHECK(back.y == Approx(point.y).margin(1e-4));
    CHECK_FALSE(mat3_inverse(mat3_scale({0.0F, 1.0F})).has_value());
}

TEST_CASE("Aabb queries") {
    const Aabb a = aabb_from_center({0.0F, 0.0F}, {2.0F, 1.0F});
    const Aabb b{{1.0F, 0.0F}, {5.0F, 3.0F}};
    const Aabb far{{10.0F, 10.0F}, {11.0F, 11.0F}};
    CHECK(aabb_valid(a));
    CHECK_FALSE(aabb_valid(Aabb{{1.0F, 1.0F}, {0.0F, 2.0F}}));
    CHECK(aabb_center(a) == Vec2{0.0F, 0.0F});
    CHECK(aabb_size(a) == Vec2{4.0F, 2.0F});
    CHECK(aabb_area(a) == 8.0F);
    CHECK(aabb_contains(a, Vec2{2.0F, 1.0F}));
    CHECK_FALSE(aabb_contains(a, Vec2{2.1F, 0.0F}));
    CHECK(aabb_overlaps(a, b));
    CHECK(aabb_overlaps(b, a));
    CHECK_FALSE(aabb_overlaps(a, far));
    CHECK(aabb_overlaps(a, Aabb{{2.0F, 1.0F}, {3.0F, 2.0F}}));
    const Aabb merged = aabb_union(a, far);
    CHECK(aabb_contains(merged, a));
    CHECK(aabb_contains(merged, far));
    CHECK(aabb_expanded(a, 1.0F) == Aabb{{-3.0F, -2.0F}, {3.0F, 2.0F}});
    CHECK_FALSE(aabb_contains(a, b));
}
