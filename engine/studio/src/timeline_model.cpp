#include "timeline_model.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "strata/jobs/job_label.h"

namespace strata::studio {
namespace {

void assign_depths(TimelineLane& lane) {
    std::sort(lane.bars.begin(), lane.bars.end(), [](const TimelineBar& left, const TimelineBar& right) {
        if (left.begin_ns != right.begin_ns) {
            return left.begin_ns < right.begin_ns;
        }
        return left.end_ns > right.end_ns;
    });
    std::vector<std::uint64_t> open_ends;
    std::uint32_t deepest = 0;
    for (TimelineBar& bar : lane.bars) {
        while (!open_ends.empty() && open_ends.back() <= bar.begin_ns) {
            open_ends.pop_back();
        }
        bar.depth = static_cast<std::uint32_t>(open_ends.size());
        deepest = std::max(deepest, bar.depth);
        open_ends.push_back(bar.end_ns);
    }
    lane.depth_count = deepest + 1;
}

std::uint64_t relative(std::uint64_t value, std::uint64_t base) {
    return value >= base ? value - base : 0;
}

}

TimelineFrame build_timeline_frame(const ecs::TickTiming& timing, const ecs::ScheduleLayout& layout) {
    TimelineFrame frame;
    frame.tick = timing.tick;
    frame.thread_count = timing.thread_count;
    frame.dropped_events = timing.dropped_events;

    std::uint64_t base = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t last = 0;
    for (const ecs::StageSpan& span : timing.stages) {
        base = std::min(base, span.begin_ns);
        last = std::max(last, span.end_ns);
    }
    for (const auto& lane : timing.lanes) {
        for (const jobs::TimingEvent& event : lane) {
            base = std::min(base, event.begin_ns);
            last = std::max(last, event.end_ns);
        }
    }
    if (timing.apply_end_ns != 0) {
        base = std::min(base, timing.apply_begin_ns);
        last = std::max(last, timing.apply_end_ns);
    }
    if (base == std::numeric_limits<std::uint64_t>::max()) {
        base = 0;
    }
    frame.total_ns = relative(last, base);

    frame.lanes.resize(timing.lanes.size());
    for (std::size_t index = 0; index < timing.lanes.size(); ++index) {
        TimelineLane& lane = frame.lanes[index];
        lane.bars.reserve(timing.lanes[index].size());
        for (const jobs::TimingEvent& event : timing.lanes[index]) {
            TimelineBar bar;
            bar.begin_ns = relative(event.begin_ns, base);
            bar.end_ns = std::max(bar.begin_ns, relative(event.end_ns, base));
            if (const auto system = ecs::system_of_job_label(jobs::JobLabel{event.label})) {
                if (*system < layout.stage_of_system.size()) {
                    bar.known_system = true;
                    bar.system = *system;
                    bar.stage = layout.stage_of_system[*system];
                }
            }
            lane.bars.push_back(bar);
            ++frame.event_count;
        }
        assign_depths(lane);
    }
    for (const ecs::StageSpan& span : timing.stages) {
        frame.stages.push_back(TimelineStageBar{span.stage, relative(span.begin_ns, base), relative(span.end_ns, base)});
    }
    if (timing.apply_end_ns != 0) {
        frame.apply_begin_ns = relative(timing.apply_begin_ns, base);
        frame.apply_end_ns = relative(timing.apply_end_ns, base);
    }
    return frame;
}

std::uint64_t nice_tick_step_ns(double span_ns, int target_tick_count) {
    if (!(span_ns > 0.0) || target_tick_count < 1) {
        return 1;
    }
    const double raw = span_ns / static_cast<double>(target_tick_count);
    double magnitude = 1.0;
    while (magnitude * 10.0 <= raw) {
        magnitude *= 10.0;
    }
    while (magnitude > raw) {
        magnitude /= 10.0;
    }
    const double fraction = raw / magnitude;
    double step = 10.0;
    if (fraction <= 1.0) {
        step = 1.0;
    } else if (fraction <= 2.0) {
        step = 2.0;
    } else if (fraction <= 5.0) {
        step = 5.0;
    }
    return std::max<std::uint64_t>(1, static_cast<std::uint64_t>(std::llround(step * magnitude)));
}

}
