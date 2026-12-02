#include <catch2/catch_test_macros.hpp>

#include "strata/baseline/module_name.h"
#include "strata/core/module_name.h"
#include "strata/ecs/module_name.h"
#include "strata/jobs/module_name.h"
#include "strata/net/module_name.h"
#include "strata/render/module_name.h"
#include "strata/samples/module_name.h"
#include "strata/sim/module_name.h"
#include "strata/studio/module_name.h"

TEST_CASE("every module links and reports its name") {
    CHECK(strata::core::module_name() == "core");
    CHECK(strata::jobs::module_name() == "jobs");
    CHECK(strata::ecs::module_name() == "ecs");
    CHECK(strata::sim::module_name() == "sim");
    CHECK(strata::net::module_name() == "net");
    CHECK(strata::render::module_name() == "render");
    CHECK(strata::studio::module_name() == "studio");
    CHECK(strata::baseline::module_name() == "baseline");
    CHECK(strata::samples::module_name() == "samples");
}
