#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>

#include "strata/core/stopwatch.h"

namespace strata::studio {

enum class ThrottleSource { none, vsync, limiter };

inline constexpr double vsync_minimum_interval_ms = 2.0;
inline constexpr double vsync_loss_fraction = 0.5;
inline constexpr int vsync_loss_frames = 30;
inline constexpr unsigned limiter_frames_per_second = 60;
inline constexpr double vsync_retry_ms = 2000.0;
inline constexpr int vsync_recovery_frames = 60;
inline constexpr double probe_settle_ms = 300.0;
inline constexpr int probe_measured_frames = 12;

struct PacingDecision {
    ThrottleSource source = ThrottleSource::none;
    double vsync_interval_ms = 0.0;
    std::string reason;
};

std::string_view throttle_name(ThrottleSource source) noexcept;
double median_of(std::span<const double> values);
PacingDecision decide_pacing(bool vsync_requested, std::span<const double> probe_frame_ms);

class VsyncWatchdog {
public:
    explicit VsyncWatchdog(double vsync_interval_ms) noexcept : interval_ms_(vsync_interval_ms) {}

    bool observe(double frame_ms) noexcept;

private:
    double interval_ms_;
    int short_streak_ = 0;
};

enum class PacingEvent { none, lost, retried, recovered };

class VsyncSupervisor {
public:
    explicit VsyncSupervisor(double vsync_interval_ms) noexcept
        : interval_ms_(vsync_interval_ms), watchdog_(vsync_interval_ms) {}

    PacingEvent observe(ThrottleSource source, double frame_ms) noexcept;

private:
    double interval_ms_;
    VsyncWatchdog watchdog_;
    double limiter_ms_ = 0.0;
    int trial_frames_ = 0;
    bool on_trial_ = false;
    bool lost_ = false;
};

class FrameLimiter {
public:
    explicit FrameLimiter(unsigned frames_per_second) noexcept;

    void wait();

private:
    double interval_ms_;
    double deadline_ms_;
    core::Stopwatch clock_;
};

struct DisplayState {
    bool known = false;
    bool asleep = false;
    double refresh_hz = 0.0;
};

DisplayState read_display_state() noexcept;
std::string describe_display(const DisplayState& state);

}
