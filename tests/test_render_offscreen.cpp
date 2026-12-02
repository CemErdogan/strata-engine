#include <catch2/catch_test_macros.hpp>

#include "strata/render/frame_target.h"

TEST_CASE("a frame target yields exact pixels without a window") {
    using strata::render::Rgba;
    const Rgba background{10, 20, 30, 255};
    const Rgba fill{200, 100, 50, 255};
    strata::render::FrameTarget target(64, 48);
    REQUIRE(target.clear(background).has_value());
    REQUIRE(target.fill_rectangle({16, 12, 32, 24}, fill).has_value());
    const auto image = target.read_back();
    REQUIRE(image.has_value());
    CHECK(image->width() == 64);
    CHECK(image->height() == 48);
    CHECK(image->at(2, 2) == background);
    CHECK(image->at(30, 20) == fill);
}

TEST_CASE("a frame target creates no context until a frame is requested") {
    strata::render::FrameTarget target(32, 32);
    CHECK_FALSE(target.context_created());
    CHECK(target.width() == 32);
    CHECK(target.height() == 32);
    REQUIRE(target.clear({1, 2, 3, 255}).has_value());
    CHECK(target.context_created());
}
