#pragma once

#include <cstdint>
#include <vector>

#include "strata/ecs/schedule_layout.h"
#include "strata/ecs/tick_timing.h"

namespace strata::studio {

struct TimelineBar {
    std::uint64_t begin_ns = 0;
    std::uint64_t end_ns = 0;
    std::uint32_t depth = 0;
    std::uint32_t system = 0;
    std::uint32_t stage = 0;
    bool known_system = false;
};

struct TimelineLane {
    std::vector<TimelineBar> bars;
    std::uint32_t depth_count = 1;
};

struct TimelineStageBar {
    std::uint32_t stage = 0;
    std::uint64_t begin_ns = 0;
    std::uint64_t end_ns = 0;
};

struct TimelineFrame {
    std::uint64_t tick = 0;
    std::uint32_t thread_count = 0;
    std::vector<TimelineLane> lanes;
    std::vector<TimelineStageBar> stages;
    std::uint64_t apply_begin_ns = 0;
    std::uint64_t apply_end_ns = 0;
    std::uint64_t total_ns = 0;
    std::uint64_t dropped_events = 0;
    std::uint64_t event_count = 0;
};

TimelineFrame build_timeline_frame(const ecs::TickTiming& timing, const ecs::ScheduleLayout& layout);

std::uint64_t nice_tick_step_ns(double span_ns, int target_tick_count);

}
