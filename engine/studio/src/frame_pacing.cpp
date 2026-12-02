#include "frame_pacing.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <thread>
#include <vector>

#if defined(__APPLE__)
#include <CoreGraphics/CoreGraphics.h>
#endif

namespace strata::studio {

std::string_view throttle_name(ThrottleSource source) noexcept {
    switch (source) {
    case ThrottleSource::none:
        return "none";
    case ThrottleSource::vsync:
        return "vsync";
    case ThrottleSource::limiter:
        return "limiter";
    }
    return "none";
}

double median_of(std::span<const double> values) {
    if (values.empty()) {
        return 0.0;
    }
    std::vector<double> sorted(values.begin(), values.end());
    std::sort(sorted.begin(), sorted.end());
    const std::size_t middle = sorted.size() / 2;
    if (sorted.size() % 2 == 1) {
        return sorted[middle];
    }
    return 0.5 * (sorted[middle - 1] + sorted[middle]);
}

PacingDecision decide_pacing(bool vsync_requested, std::span<const double> probe_frame_ms) {
    PacingDecision decision;
    if (!vsync_requested) {
        decision.source = ThrottleSource::none;
        decision.reason = "vertical sync was switched off with --no-vsync";
        return decision;
    }
    const double interval = median_of(probe_frame_ms);
    if (interval >= vsync_minimum_interval_ms) {
        decision.source = ThrottleSource::vsync;
        decision.vsync_interval_ms = interval;
        decision.reason = std::format("an empty frame took {:.2f} ms to present, so the display paces the window", interval);
        return decision;
    }
    decision.source = ThrottleSource::limiter;
    decision.vsync_interval_ms = interval;
    decision.reason = std::format("an empty frame took {:.2f} ms to present, so the display does not pace the window "
                                  "and the {} frames per second limiter is used instead",
                                  interval, limiter_frames_per_second);
    return decision;
}

bool VsyncWatchdog::observe(double frame_ms) noexcept {
    if (frame_ms < interval_ms_ * vsync_loss_fraction) {
        ++short_streak_;
    } else {
        short_streak_ = 0;
    }
    return short_streak_ >= vsync_loss_frames;
}

PacingEvent VsyncSupervisor::observe(ThrottleSource source, double frame_ms) noexcept {
    if (source == ThrottleSource::vsync) {
        if (watchdog_.observe(frame_ms)) {
            lost_ = true;
            on_trial_ = false;
            limiter_ms_ = 0.0;
            return PacingEvent::lost;
        }
        if (on_trial_ && ++trial_frames_ >= vsync_recovery_frames) {
            on_trial_ = false;
            return PacingEvent::recovered;
        }
        return PacingEvent::none;
    }
    if (source != ThrottleSource::limiter || !lost_) {
        return PacingEvent::none;
    }
    limiter_ms_ += frame_ms;
    if (limiter_ms_ < vsync_retry_ms) {
        return PacingEvent::none;
    }
    limiter_ms_ = 0.0;
    watchdog_ = VsyncWatchdog(interval_ms_);
    trial_frames_ = 0;
    on_trial_ = true;
    return PacingEvent::retried;
}

namespace {

constexpr double spin_margin_ms = 1.0;

}

FrameLimiter::FrameLimiter(unsigned frames_per_second) noexcept
    : interval_ms_(1000.0 / static_cast<double>(frames_per_second)), deadline_ms_(interval_ms_) {}

void FrameLimiter::wait() {
    for (;;) {
        const double remaining = deadline_ms_ - clock_.elapsed_ms();
        if (remaining <= 0.0) {
            break;
        }
        if (remaining > spin_margin_ms) {
            std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(remaining - spin_margin_ms));
        } else {
            std::this_thread::yield();
        }
    }
    deadline_ms_ += interval_ms_;
    const double now = clock_.elapsed_ms();
    if (now > deadline_ms_ + interval_ms_) {
        deadline_ms_ = now + interval_ms_;
    }
}

DisplayState read_display_state() noexcept {
    DisplayState state;
#if defined(__APPLE__)
    const CGDirectDisplayID display = CGMainDisplayID();
    state.known = true;
    state.asleep = CGDisplayIsAsleep(display) != 0;
    if (CGDisplayModeRef mode = CGDisplayCopyDisplayMode(display)) {
        state.refresh_hz = CGDisplayModeGetRefreshRate(mode);
        CGDisplayModeRelease(mode);
    }
#endif
    return state;
}

std::string describe_display(const DisplayState& state) {
    if (!state.known) {
        return "display state unknown";
    }
    if (state.refresh_hz > 0.0) {
        return std::format("display {} at {:.0f} Hz", state.asleep ? "asleep" : "awake", state.refresh_hz);
    }
    return std::format("display {}", state.asleep ? "asleep" : "awake");
}

}
