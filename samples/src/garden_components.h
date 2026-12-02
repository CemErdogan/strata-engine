#pragma once

#include <cstdint>
#include <vector>

#include "strata/core/vec2.h"
#include "strata/sim/flock_kernels.h"

namespace strata::samples::garden {

struct GardenControl {
    std::uint64_t bits = 0;
};

struct Species {
    std::uint32_t id = 0;
};

struct Vigor {
    std::uint32_t ticks = 0;
};

struct GardenTally {
    std::uint64_t catches = 0;
};

struct CatchCount {
    std::uint32_t value = 0;
};

struct GardenSettings {
    float width = 1000.0F;
    float height = 1000.0F;
    float radius = 20.0F;
    float separation_radius = 8.0F;
    float predator_spacing = 16.0F;
    float prey_cohesion = 0.08F;
    float prey_alignment = 0.5F;
    float prey_separation = 20.0F;
    float predator_separation = 14.0F;
    float flee_gain = 160.0F;
    float pursue_gain = 90.0F;
    float catch_radius = 5.0F;
    float prey_speed = 60.0F;
    float startle_speed = 84.0F;
    float predator_speed = 66.0F;
    float boundary_margin = 60.0F;
    float boundary_gain = 2.0F;
    float wander = 40.0F;
    float predator_wander = 28.0F;
    float pointer_accel = 150.0F;
    float pointer_reach = 140.0F;
    float pointer_core = 24.0F;
    float pointer_swirl = 0.45F;
    float pointer_strength = 1.0F;
    std::uint32_t startle_ticks = 90;
    std::uint32_t rest_ticks = 90;
    std::uint32_t cell_cap = 16;
    std::uint32_t scripted_pointer = 1;
};

struct Slot {
    core::Vec2 position;
    core::Vec2 velocity;
    std::uint32_t species = 0;
    std::uint32_t item = 0;
};

struct GardenFrame {
    explicit GardenFrame(const sim::workloads::flock::Settings& settings) : snapshot(settings) {}

    GardenFrame(const GardenFrame&) = delete;
    GardenFrame& operator=(const GardenFrame&) = delete;

    sim::workloads::flock::Snapshot snapshot;
    std::vector<std::uint8_t> species;
    std::vector<Slot> slots;
    std::vector<std::vector<std::uint32_t>> chunk_base;
};

}
