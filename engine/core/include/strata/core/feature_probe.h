#pragma once

namespace strata::core {

struct FeatureProbeResult {
    bool expected = false;
    bool span = false;
    bool jthread = false;
    bool std_move_only_function = false;
    bool move_only_function = false;
    bool print = false;
    bool parallel_stl = false;
};

FeatureProbeResult run_feature_probe();

}
