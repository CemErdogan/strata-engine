#include <catch2/catch_test_macros.hpp>

#include "strata/core/feature_probe.h"
#include "strata/core/module_name.h"

TEST_CASE("core reports its module name") {
    REQUIRE(strata::core::module_name() == "core");
}

TEST_CASE("every required C++23 library feature works") {
    const auto result = strata::core::run_feature_probe();
    CHECK(result.expected);
    CHECK(result.span);
    CHECK(result.jthread);
    CHECK(result.move_only_function);
    CHECK(result.print);
    INFO("parallel_stl = " << result.parallel_stl);
    SUCCEED();
}

#include "strata/core/move_only_function.h"

#include <memory>

TEST_CASE("MoveOnlyFunction holds move-only callables") {
    strata::core::MoveOnlyFunction<int(int)> empty;
    CHECK_FALSE(static_cast<bool>(empty));
    auto owned = std::make_unique<int>(4);
    strata::core::MoveOnlyFunction<int(int)> function([p = std::move(owned)](int x) { return *p + x; });
    REQUIRE(static_cast<bool>(function));
    CHECK(function(3) == 7);
    auto moved = std::move(function);
    CHECK(moved(1) == 5);
}
