#include "strata/core/feature_probe.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <expected>
#include <memory>
#include <print>
#include <span>
#include <thread>
#include <utility>

#include "strata/core/feature_config.h"
#include "strata/core/move_only_function.h"

namespace strata::core {
namespace {

std::expected<int, int> parse_positive(int value) {
    if (value > 0) {
        return value;
    }
    return std::unexpected(value);
}

bool probe_expected() {
    const auto good = parse_positive(3);
    const auto bad = parse_positive(-1);
    return good.has_value() && *good == 3 && !bad.has_value() && bad.error() == -1;
}

bool probe_span() {
    std::array<int, 4> data{1, 2, 3, 4};
    const std::span<int> all(data);
    const auto middle = all.subspan(1, 2);
    return middle.size() == 2 && middle[0] == 2 && middle[1] == 3;
}

bool probe_jthread() {
    std::atomic<int> value{0};
    {
        std::jthread worker([&value] { value.store(7); });
    }
    return value.load() == 7;
}

bool probe_move_only_function() {
    auto owned = std::make_unique<int>(5);
    MoveOnlyFunction<int()> function([captured = std::move(owned)] { return *captured; });
    return function() == 5;
}

bool probe_print() {
    std::FILE* file = std::tmpfile();
    if (file == nullptr) {
        return false;
    }
    std::print(file, "{}-{}", 1, "x");
    std::fflush(file);
    const long written = std::ftell(file);
    std::fclose(file);
    return written == 3;
}

}

FeatureProbeResult run_feature_probe() {
    FeatureProbeResult result;
    result.expected = probe_expected();
    result.span = probe_span();
    result.jthread = probe_jthread();
    result.std_move_only_function = STRATA_HAS_STD_MOVE_ONLY_FUNCTION != 0;
    result.move_only_function = probe_move_only_function();
    result.print = probe_print();
    result.parallel_stl = STRATA_HAS_PARALLEL_STL != 0;
    return result;
}

}
