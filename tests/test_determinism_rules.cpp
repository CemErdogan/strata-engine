#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstddef>
#include <fstream>
#include <string>
#include <string_view>

#include "strata/core/mat3.h"

namespace {

constexpr float one_plus_2_pow_minus_12 = 1.0F + 0x1p-12F;
constexpr float one_plus_2_pow_minus_11_plus_2_pow_minus_23 = 1.0F + 0x1p-11F + 0x1p-23F;
constexpr float one_minus_2_pow_minus_24 = 1.0F - 0x1p-24F;

[[gnu::noinline]] float multiply_then_subtract(float a, float b, float c, float d) {
    return a * b - c * d;
}

bool is_project_source(std::string_view file) {
    for (const std::string_view directory : {"/engine/", "/baseline/", "/samples/", "/app/", "/tests/", "/bench/"}) {
        const std::string prefix = std::string(STRATA_SOURCE_DIR) + std::string(directory);
        if (file.starts_with(prefix)) {
            return true;
        }
    }
    return false;
}

}

TEST_CASE("the chosen inputs separate a fused multiply-add from two rounded operations") {
    volatile float a = one_plus_2_pow_minus_12;
    volatile float c = one_plus_2_pow_minus_11_plus_2_pow_minus_23;
    volatile float d = one_minus_2_pow_minus_24;
    const float fused_first = std::fma(a, a, -(c * d));
    const float fused_second = std::fma(-c, d, a * a);
    CHECK(fused_first != 0.0F);
    CHECK(fused_second != 0.0F);
    CHECK(multiply_then_subtract(a, a, c, d) == 0.0F);
}

TEST_CASE("engine code compiled into the core library does not contract a multiply and a subtract") {
    strata::core::Mat3 matrix;
    matrix.m[0][0] = 0.0F;
    matrix.m[0][1] = 1.0F;
    matrix.m[0][2] = 0.0F;
    matrix.m[1][0] = 1.0F;
    matrix.m[1][1] = one_plus_2_pow_minus_12;
    matrix.m[1][2] = one_plus_2_pow_minus_11_plus_2_pow_minus_23;
    matrix.m[2][0] = 0.0F;
    matrix.m[2][1] = one_minus_2_pow_minus_24;
    matrix.m[2][2] = one_plus_2_pow_minus_12;
    const auto inverse = strata::core::mat3_inverse(matrix);
    REQUIRE(inverse.has_value());
    CHECK(inverse->m[0][0] == 0.0F);
}

TEST_CASE("every project translation unit is compiled without contraction or fast math") {
    std::ifstream stream(STRATA_COMPILE_COMMANDS);
    REQUIRE(stream.good());
    const nlohmann::json commands = nlohmann::json::parse(stream);
    std::size_t checked = 0;
    for (const nlohmann::json& entry : commands) {
        const std::string file = entry.at("file").get<std::string>();
        if (!is_project_source(file)) {
            continue;
        }
        const std::string command = entry.contains("command") ? entry.at("command").get<std::string>() : std::string();
        INFO(file);
        CHECK(command.find("-ffp-contract=off") != std::string::npos);
        for (const std::string_view forbidden :
             {"-ffast-math", "-Ofast", "-ffp-contract=fast", "-ffp-contract=on", "-funsafe-math-optimizations"}) {
            CHECK(command.find(forbidden) == std::string::npos);
        }
        ++checked;
    }
    CHECK(checked > 50);
}
