#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "strata/jobs/job_label.h"
#include "strata/jobs/scheduler.h"
#include "strata/jobs/timing_event.h"

namespace strata::ecs {

struct StageSpan {
    std::uint32_t stage = 0;
    std::uint64_t begin_ns = 0;
    std::uint64_t end_ns = 0;
};

struct TickTiming {
    std::uint64_t tick = 0;
    std::uint32_t thread_count = 0;
    std::vector<std::vector<jobs::TimingEvent>> lanes;
    std::vector<StageSpan> stages;
    std::uint64_t apply_begin_ns = 0;
    std::uint64_t apply_end_ns = 0;
    std::uint64_t dropped_events = 0;
    bool valid = false;
};

constexpr jobs::JobLabel system_job_label(std::uint32_t system_index) noexcept {
    return jobs::JobLabel{system_index + 1};
}

constexpr std::optional<std::uint32_t> system_of_job_label(jobs::JobLabel label) noexcept {
    if (label.id == 0) {
        return std::nullopt;
    }
    return label.id - 1;
}

class TickTimingRecorder {
public:
    void begin(const jobs::Scheduler& scheduler, std::uint64_t tick, TickTiming& out);
    void finish(const jobs::Scheduler& scheduler, TickTiming& out);

private:
    std::vector<std::uint64_t> cursors_;
};

}
