#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "strata/core/vec2.h"
#include "strata/ecs/chunk_results.h"
#include "strata/ecs/entity.h"
#include "strata/samples/last_block.h"
#include "strata/sim/spatial_grid.h"

namespace strata::samples::block {

struct BlockControl {
    std::uint64_t bits = 0;
};

struct WalkerKind {
    std::uint8_t id = 0;
};

struct Health {
    std::int32_t points = 0;
};

struct Mood {
    std::uint16_t stuck = 0;
    std::uint16_t going_around = 0;
};

struct WayTile {
    std::array<std::uint8_t, tile_cell_count> cells{};
};

inline constexpr std::uint32_t player_gate_side = 4;

struct GateSite {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t side = 0;
    std::uint32_t cells = 0;
    std::uint32_t slice = 0;
};

struct GateClock {
    std::uint32_t next_wave_tick = 0;
    std::uint32_t wave = 0;
    std::uint32_t queued = 0;
};

struct FlowTile {
    std::array<std::uint8_t, tile_cell_count> cells{};
};

struct TileIndex {
    std::uint32_t value = 0;
};

struct WallSite {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t kind = 0;
};

struct UnitSite {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
};

struct UnitKind {
    std::uint8_t id = 0;
};

struct Rooftop {};

struct Weapon {
    std::uint32_t cooldown = 0;
    std::uint32_t flash = 0;
};

struct Target {
    ecs::Entity entity;
    float x = 0.0F;
    float y = 0.0F;
};

struct Redeploy {
    std::uint32_t ticks = 0;
    std::uint32_t from_x = 0;
    std::uint32_t from_y = 0;
};

struct Rocket {
    float velocity_x = 0.0F;
    float velocity_y = 0.0F;
    float target_x = 0.0F;
    float target_y = 0.0F;
    std::uint32_t fuse = 0;
    std::uint32_t kind = 0;
};

struct BlockRules {
    std::uint32_t columns = 0;
    std::uint32_t rows = 0;
    std::uint32_t tiles_x = 0;
    std::uint32_t tiles_y = 0;
    std::uint32_t gate_count = 0;
    std::uint32_t stress_walkers = 0;
    std::uint64_t city_fingerprint = 0;
    FlowCosts costs;
    float core_x = 0.0F;
    float core_y = 0.0F;
    std::uint32_t patience_units = 0;
    std::uint32_t way_wall_penalty = 0;
};

struct RunState {
    std::uint32_t phase = static_cast<std::uint32_t>(Phase::build);
    std::uint32_t peak_walkers = 0;
    std::uint64_t defence_ticks = 0;
    std::uint32_t structural_changes = 0;
    std::uint32_t live_walkers = 0;
    std::uint64_t structural_total = 0;
};

struct Budget {
    std::array<std::uint32_t, wall_kind_count> wall_budget{};
    std::array<std::uint32_t, unit_kind_count> unit_budget{};
    std::array<std::uint32_t, wall_kind_count> walls_used{};
    std::array<std::uint32_t, unit_kind_count> units_used{};
};

struct CommandLedger {
    std::uint32_t seen_serial = 0;
    std::uint32_t last_result = 0;
    std::uint32_t last_kind = 0;
    std::uint32_t accepted = 0;
    std::uint32_t rejected = 0;
    std::uint32_t autoplay = 0;
    std::uint32_t structural_this_tick = 0;
    std::uint32_t games = 0;
};

struct CoreState {
    std::int32_t health = core_full_health;
    std::uint32_t arrivals_this_tick = 0;
    std::uint64_t breaches = 0;
};

struct HordeTally {
    std::uint64_t spawned = 0;
    std::uint64_t spawned_this_tick = 0;
};

struct BattleTally {
    std::uint64_t kills = 0;
    std::uint32_t kills_this_tick = 0;
    std::uint32_t attacks_this_tick = 0;
    std::uint32_t pressing = 0;
    std::uint32_t peak_pressing = 0;
};

struct GunTally {
    std::uint64_t shots = 0;
    std::uint64_t rockets_fired = 0;
    std::uint32_t rockets_this_tick = 0;
    std::uint32_t hits_this_tick = 0;
};

struct BlastTally {
    std::uint64_t detonations = 0;
    std::uint32_t detonations_this_tick = 0;
    std::uint32_t hits_this_tick = 0;
};

struct SiegeTally {
    std::uint32_t walls_lost = 0;
    std::uint32_t units_lost = 0;
    std::uint32_t lost_this_tick = 0;
    std::uint32_t attacks_applied = 0;
};

struct FlowState {
    std::uint32_t dirty = 0;
    std::uint32_t rebuilds = 0;
};

inline constexpr std::uint32_t slot_item_mask = 0x00ffffffU;
inline constexpr std::uint32_t slot_stuck_bit = 1U << 24U;
inline constexpr std::uint32_t slot_around_bit = 1U << 25U;

struct HordeSlot {
    core::Vec2 position;
    float radius = 0.0F;
    std::uint32_t item_and_mood = 0;

    std::uint32_t item() const noexcept { return item_and_mood & slot_item_mask; }
};

struct Hit {
    std::uint32_t item = 0;
    std::int32_t damage = 0;
};

struct Attack {
    std::uint32_t cell = 0;
    std::int32_t damage = 0;
};

struct MoveCounters {
    std::int32_t core_damage = 0;
    std::uint32_t arrivals = 0;
    std::uint32_t kills = 0;
    std::uint32_t pressing = 0;
};

struct Mouth {
    float low_y = 0.0F;
    float high_y = 0.0F;
    float inner = 0.0F;
    std::uint32_t row = 0;
    bool open = true;
};

struct FieldMarch {
    float wall_x = 0.0F;
    std::uint32_t wall_column = 0;
    std::uint32_t count = 0;
    std::array<Mouth, maximum_entrances> mouths{};
};

struct HordeFrame {
    explicit HordeFrame(const sim::SpatialGridConfig& config) : grid(config) {}

    HordeFrame(const HordeFrame&) = delete;
    HordeFrame& operator=(const HordeFrame&) = delete;

    std::vector<core::Vec2> positions;
    std::vector<core::Vec2> velocities;
    std::vector<float> radii;
    std::vector<ecs::Entity> entities;
    std::vector<std::uint32_t> item_of_entity;
    std::vector<std::uint32_t> mood_bits;
    std::vector<std::uint8_t> held;
    std::vector<std::uint8_t> stuck_now;
    std::vector<std::int32_t> damage;
    sim::SpatialGrid grid;
    std::vector<HordeSlot> slots;
    std::vector<std::vector<std::uint32_t>> chunk_base;
    std::vector<Hit> gun_hits;
    std::vector<Hit> blast_hits;
    ecs::ChunkOutputs<Hit> blast_outputs;
    std::vector<Attack> attacks;
    ecs::ChunkOutputs<Attack> attack_outputs;
    std::vector<MoveCounters> move_counters;
    std::vector<std::uint32_t> hurt_kills;
    std::vector<std::int32_t> siege_damage;
};

struct TileTable {
    const FlowTile* const* tiles = nullptr;
    std::uint32_t tiles_x = 0;
    std::uint32_t columns = 0;
    std::uint32_t rows = 0;

    std::uint8_t at(std::uint32_t x, std::uint32_t y) const noexcept {
        return tiles[(y / tile_side) * tiles_x + x / tile_side]->cells[(y % tile_side) * tile_side + x % tile_side];
    }

    std::uint32_t column_of(float world_x) const noexcept {
        const float cell = world_x * (1.0F / cell_size);
        if (!(cell > 0.0F)) {
            return 0;
        }
        const auto column = static_cast<std::uint32_t>(cell);
        return column < columns ? column : columns - 1;
    }

    std::uint32_t row_of(float world_y) const noexcept {
        const float cell = world_y * (1.0F / cell_size);
        if (!(cell > 0.0F)) {
            return 0;
        }
        const auto row = static_cast<std::uint32_t>(cell);
        return row < rows ? row : rows - 1;
    }

    std::uint8_t at_world(float world_x, float world_y) const noexcept {
        return at(column_of(world_x), row_of(world_y));
    }
};

struct WayTable {
    const WayTile* const* tiles = nullptr;
    std::uint32_t tiles_x = 0;

    std::uint8_t at(std::uint32_t x, std::uint32_t y) const noexcept {
        return tiles[(y / tile_side) * tiles_x + x / tile_side]->cells[(y % tile_side) * tile_side + x % tile_side];
    }
};

constexpr core::Vec2 cell_center(std::uint32_t x, std::uint32_t y) noexcept {
    return core::Vec2{(static_cast<float>(x) + 0.5F) * cell_size, (static_cast<float>(y) + 0.5F) * cell_size};
}

}
