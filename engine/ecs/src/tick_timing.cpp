#include "strata/ecs/tick_timing.h"

#include <array>
#include <span>

namespace strata::ecs {

void TickTimingRecorder::begin(const jobs::Scheduler& scheduler, std::uint64_t tick, TickTiming& out) {
    const std::uint32_t threads = scheduler.thread_count();
    cursors_.resize(threads);
    for (std::uint32_t worker = 0; worker < threads; ++worker) {
        cursors_[worker] = scheduler.timing_ring(worker).written();
    }
    out.tick = tick;
    out.thread_count = threads;
    out.lanes.resize(threads);
    for (std::vector<jobs::TimingEvent>& lane : out.lanes) {
        lane.clear();
    }
    out.stages.clear();
    out.apply_begin_ns = 0;
    out.apply_end_ns = 0;
    out.dropped_events = 0;
    out.valid = false;
}

void TickTimingRecorder::finish(const jobs::Scheduler& scheduler, TickTiming& out) {
    std::array<jobs::TimingEvent, 256> batch{};
    for (std::uint32_t worker = 0; worker < out.thread_count; ++worker) {
        const jobs::TimingRing& ring = scheduler.timing_ring(worker);
        while (true) {
            const jobs::TimingReadResult result = ring.read(cursors_[worker], std::span<jobs::TimingEvent>(batch));
            out.dropped_events += result.dropped;
            out.lanes[worker].insert(out.lanes[worker].end(), batch.begin(),
                                     batch.begin() + static_cast<std::ptrdiff_t>(result.copied));
            if (result.copied == 0 && result.dropped == 0) {
                break;
            }
        }
    }
    out.valid = true;
}

}
