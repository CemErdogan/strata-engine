#include "strata/samples/last_block.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <vector>

#include "block_components.h"
#include "block_draw.h"
#include "block_kernels.h"
#include "block_placement.h"
#include "block_script.h"
#include "strata/core/assertion.h"
#include "strata/ecs/query.h"
#include "strata/ecs/read_view.h"
#include "strata/ecs/system_params.h"
#include "strata/jobs/parallel_for.h"
#include "strata/sim/workload_components.h"

namespace strata::samples::block {
namespace {

using ecs::Query;
using ecs::Read;
using ecs::Res;
using ecs::ResMut;
using ecs::SystemContext;
using ecs::Without;
using ecs::Write;
using sim::workloads::GridStamp;
using sim::workloads::Position;
using sim::workloads::Velocity;
using Commands = ecs::Commands;

using TileReadQuery = Query<Read<FlowTile>, Read<TileIndex>>;
using TileWriteQuery = Query<Write<FlowTile>, Read<TileIndex>>;
using WayReadQuery = Query<Read<WayTile>, Read<TileIndex>>;
using WayWriteQuery = Query<Write<WayTile>, Read<TileIndex>>;
using ControlQuery = Query<Read<BlockControl>>;
using GateQuery = Query<Read<GateSite>, Write<GateClock>>;
using CensusQuery = Query<Read<WalkerKind>>;
using StandingQuery = Query<Read<Position>, Read<WalkerKind>>;
using GridQuery = Query<Read<Position>, Read<Velocity>, Read<WalkerKind>, Read<Mood>>;
using MoodQuery = Query<Write<Mood>, Read<WalkerKind>>;
using SteerQuery = Query<Write<Velocity>, Read<WalkerKind>>;
using HurtQuery = Query<Write<Health>, Read<WalkerKind>>;
using MoveQuery = Query<Write<Position>, Read<Velocity>, Read<WalkerKind>, Read<Health>>;
using WallQuery = Query<Read<WallSite>>;
using WallHealthQuery = Query<Write<Health>, Read<WallSite>>;
using UnitEditQuery = Query<Write<UnitSite>, Write<Redeploy>, Write<Target>, Read<UnitKind>>;
using UnitAimQuery = Query<Write<Weapon>, Write<Target>, Write<Redeploy>, Read<UnitKind>, Read<UnitSite>>;
using UnitHealthQuery = Query<Write<Health>, Read<UnitSite>, Without<Rooftop>>;
using RocketQuery = Query<Write<Position>, Write<Rocket>>;
using RocketCensusQuery = Query<Read<Rocket>>;

constexpr std::size_t slot_fill_grain = 2048;
constexpr std::uint32_t horde_grid_ranges = 2;
constexpr std::uint32_t kind_bits = 4;
constexpr std::uint32_t cell_bits = 12;
constexpr std::uint64_t kind_mask = (1ULL << kind_bits) - 1;
constexpr std::uint64_t cell_mask = (1ULL << cell_bits) - 1;
constexpr std::uint32_t x_shift = kind_bits;
constexpr std::uint32_t y_shift = x_shift + cell_bits;
constexpr std::uint32_t from_x_shift = y_shift + cell_bits;
constexpr std::uint32_t from_y_shift = from_x_shift + cell_bits;
constexpr std::uint32_t serial_shift = from_y_shift + cell_bits;

struct BlockScratch final : sim::SceneScratch {
    BlockScratch(CityMap generated, const sim::SpatialGridConfig& grid_config)
        : city(std::move(generated)), frame(grid_config) {}

    CityMap city;
    std::vector<std::vector<std::uint32_t>> yards;
    FieldMarch march;
    FlowField field;
    HordeFrame frame;
    std::vector<ScriptedCommand> plan;
    std::vector<FlowTile*> writable_tiles;
    std::vector<const FlowTile*> steer_tiles;
    std::vector<const WayTile*> steer_ways;
    std::vector<const WayTile*> mood_ways;
    std::vector<WayTile*> writable_ways;
    FlowField way_field;
    std::vector<const FlowTile*> aim_tiles;
    std::vector<const FlowTile*> move_tiles;
    std::vector<std::uint32_t> blast_counts;
    std::vector<CellRect> spawn_areas;
    std::vector<CrowdBin> crowd_bins;
    std::vector<CellRect> cleared_sites;
    std::vector<std::uint32_t> touched_cells;
};

struct TileAccess {
    FlowTile* const* tiles = nullptr;
    std::uint32_t tiles_x = 0;
    std::uint32_t columns = 0;
    std::uint32_t rows = 0;

    bool contains(std::int64_t x, std::int64_t y) const noexcept {
        return x >= 0 && y >= 0 && x < static_cast<std::int64_t>(columns) && y < static_cast<std::int64_t>(rows);
    }

    std::uint8_t& cell(std::uint32_t x, std::uint32_t y) const noexcept {
        return tiles[(y / tile_side) * tiles_x + x / tile_side]->cells[(y % tile_side) * tile_side + x % tile_side];
    }

    void set(const CellRect& rect, std::uint8_t flags) const noexcept {
        for (std::uint32_t y = rect.y; y < rect.y + rect.height; ++y) {
            for (std::uint32_t x = rect.x; x < rect.x + rect.width; ++x) {
                cell(x, y) |= flags;
            }
        }
    }

    void clear(const CellRect& rect, std::uint8_t flags) const noexcept {
        for (std::uint32_t y = rect.y; y < rect.y + rect.height; ++y) {
            for (std::uint32_t x = rect.x; x < rect.x + rect.width; ++x) {
                cell(x, y) = static_cast<std::uint8_t>(cell(x, y) & ~flags);
            }
        }
    }
};

bool defence_is_running(const RunState& run) noexcept {
    return run.phase == static_cast<std::uint32_t>(Phase::defence);
}

bool build_is_open(const RunState& run) noexcept {
    return run.phase == static_cast<std::uint32_t>(Phase::build);
}

bool defence_is_paused(const RunState& run) noexcept {
    return run.phase == static_cast<std::uint32_t>(Phase::paused);
}

bool placing_is_open(const RunState& run) noexcept {
    return build_is_open(run) || defence_is_paused(run);
}

FlowTile tile_from_cells(std::span<const std::uint8_t> cells, std::uint32_t columns, std::uint32_t rows,
                         std::uint32_t tile_x, std::uint32_t tile_y) {
    FlowTile tile;
    tile.cells.fill(cell_solid);
    for (std::uint32_t local_y = 0; local_y < tile_side; ++local_y) {
        const std::uint32_t y = tile_y * tile_side + local_y;
        if (y >= rows) {
            break;
        }
        const std::uint32_t first_x = tile_x * tile_side;
        const std::uint32_t run = std::min(tile_side, columns - first_x);
        std::memcpy(tile.cells.data() + static_cast<std::size_t>(local_y) * tile_side,
                    cells.data() + static_cast<std::size_t>(y) * columns + first_x, run);
    }
    return tile;
}

void copy_tile_flags(const FlowTile& tile, std::span<std::uint8_t> flags, std::uint32_t columns, std::uint32_t rows,
                     std::uint32_t tile_x, std::uint32_t tile_y) {
    for (std::uint32_t local_y = 0; local_y < tile_side; ++local_y) {
        const std::uint32_t y = tile_y * tile_side + local_y;
        if (y >= rows) {
            break;
        }
        const std::uint32_t first_x = tile_x * tile_side;
        const std::uint32_t run = std::min(tile_side, columns - first_x);
        for (std::uint32_t local_x = 0; local_x < run; ++local_x) {
            flags[static_cast<std::size_t>(y) * columns + first_x + local_x] =
                tile.cells[static_cast<std::size_t>(local_y) * tile_side + local_x] & cell_flag_mask;
        }
    }
}

void load_field_flags(FlowField& field, const std::vector<FlowTile*>& tiles, const BlockRules& rules) {
    for (std::uint32_t tile = 0; tile < tiles.size(); ++tile) {
        copy_tile_flags(*tiles[tile], field.flags(), rules.columns, rules.rows, tile % rules.tiles_x,
                        tile / rules.tiles_x);
    }
}

template <typename TileQuery>
TileTable gather_tiles(SystemContext& context, TileQuery& query, const BlockRules& rules,
                       std::vector<const FlowTile*>& table) {
    table.assign(static_cast<std::size_t>(rules.tiles_x) * rules.tiles_y, nullptr);
    query.for_each_chunk(context, [&table](const auto& view) {
        const auto indices = view.template read<TileIndex>();
        const FlowTile* tiles = view.template read<FlowTile>().data();
        for (std::uint32_t row = 0; row < view.size(); ++row) {
            table[indices[row].value] = tiles + row;
        }
    });
    return TileTable{table.data(), rules.tiles_x, rules.columns, rules.rows};
}

template <typename WayQuery>
WayTable gather_ways(SystemContext& context, WayQuery& query, const BlockRules& rules,
                     std::vector<const WayTile*>& table) {
    table.assign(static_cast<std::size_t>(rules.tiles_x) * rules.tiles_y, nullptr);
    query.for_each_chunk(context, [&table](const auto& view) {
        const auto indices = view.template read<TileIndex>();
        const WayTile* ways = view.template read<WayTile>().data();
        for (std::uint32_t row = 0; row < view.size(); ++row) {
            table[indices[row].value] = ways + row;
        }
    });
    return WayTable{table.data(), rules.tiles_x};
}

template <typename TileQuery>
TileAccess gather_writable_tiles(SystemContext& context, TileQuery& query, const BlockRules& rules,
                                 std::vector<FlowTile*>& table) {
    table.assign(static_cast<std::size_t>(rules.tiles_x) * rules.tiles_y, nullptr);
    query.for_each_chunk(context, [&table](const auto& view) {
        const auto indices = view.template read<TileIndex>();
        FlowTile* tiles = view.template write<FlowTile>().data();
        for (std::uint32_t row = 0; row < view.size(); ++row) {
            table[indices[row].value] = tiles + row;
        }
    });
    return TileAccess{table.data(), rules.tiles_x, rules.columns, rules.rows};
}

void register_types(sim::SceneSimulation& simulation) {
    ecs::World& world = simulation.world();
    const ecs::ComponentId control_id = world.register_component<BlockControl>();
    STRATA_ASSERT_MSG(control_id == 0, "the last block control component must be the first registered component");
    world.register_component<Position>();
    world.register_component<Velocity>();
    world.register_component<WalkerKind>();
    world.register_component<Health>();
    world.register_component<GateSite>();
    world.register_component<GateClock>();
    world.register_component<FlowTile>();
    world.register_component<TileIndex>();
    world.register_component<WallSite>();
    world.register_component<UnitSite>();
    world.register_component<UnitKind>();
    world.register_component<Rooftop>();
    world.register_component<Weapon>();
    world.register_component<Target>();
    world.register_component<Redeploy>();
    world.register_component<Rocket>();
    world.register_component<Mood>();
    world.register_component<WayTile>();
    simulation.reflect<BlockControl>("Control", {STRATA_FIELD(BlockControl, bits)});
    simulation.reflect<Position>("Position", {STRATA_FIELD(Position, x), STRATA_FIELD(Position, y)});
    simulation.reflect<Velocity>("Velocity", {STRATA_FIELD(Velocity, x), STRATA_FIELD(Velocity, y)});
    simulation.reflect<WalkerKind>("WalkerKind", {STRATA_FIELD(WalkerKind, id)});
    simulation.reflect<Health>("Health", {STRATA_FIELD(Health, points)});
    simulation.reflect<GateSite>("GateSite", {STRATA_FIELD(GateSite, x), STRATA_FIELD(GateSite, y),
                                              STRATA_FIELD(GateSite, width), STRATA_FIELD(GateSite, height)});
    simulation.reflect<GateClock>("GateClock", {STRATA_FIELD(GateClock, next_wave_tick),
                                                STRATA_FIELD(GateClock, wave), STRATA_FIELD(GateClock, queued)});
    simulation.reflect<FlowTile>("FlowTile", {});
    simulation.reflect<TileIndex>("TileIndex", {STRATA_FIELD(TileIndex, value)});
    simulation.reflect<WallSite>("WallSite", {STRATA_FIELD(WallSite, x), STRATA_FIELD(WallSite, y),
                                              STRATA_FIELD(WallSite, width), STRATA_FIELD(WallSite, height),
                                              STRATA_FIELD(WallSite, kind)});
    simulation.reflect<UnitSite>("UnitSite", {STRATA_FIELD(UnitSite, x), STRATA_FIELD(UnitSite, y)});
    simulation.reflect<UnitKind>("UnitKind", {STRATA_FIELD(UnitKind, id)});
    simulation.reflect<Rooftop>("Rooftop", {});
    simulation.reflect<Weapon>("Weapon", {STRATA_FIELD(Weapon, cooldown), STRATA_FIELD(Weapon, flash)});
    simulation.reflect<Target>("Target", {STRATA_FIELD(Target, x), STRATA_FIELD(Target, y)});
    simulation.reflect<Redeploy>("Redeploy", {STRATA_FIELD(Redeploy, ticks)});
    simulation.reflect<Mood>("Mood", {});
    simulation.reflect<WayTile>("WayTile", {});
    simulation.reflect<Rocket>("Rocket", {STRATA_FIELD(Rocket, target_x), STRATA_FIELD(Rocket, target_y),
                                          STRATA_FIELD(Rocket, fuse)});
}

WayTile ways_of(const FlowTile& tile) noexcept {
    WayTile ways;
    for (std::size_t cell = 0; cell < tile.cells.size(); ++cell) {
        ways.cells[cell] = tile.cells[cell] & flow_direction_mask;
    }
    return ways;
}

void create_tiles(ecs::World& world, const BlockRules& rules, const FlowField& field) {
    for (std::uint32_t tile_y = 0; tile_y < rules.tiles_y; ++tile_y) {
        for (std::uint32_t tile_x = 0; tile_x < rules.tiles_x; ++tile_x) {
            const FlowTile tile = tile_from_cells(field.cells(), rules.columns, rules.rows, tile_x, tile_y);
            world.create_with(TileIndex{tile_y * rules.tiles_x + tile_x}, tile, ways_of(tile));
        }
    }
}

GateClock initial_gate_clock(std::uint32_t ordinal) noexcept {
    GateClock clock;
    clock.next_wave_tick = first_wave_tick + ordinal * gate_stagger_ticks;
    return clock;
}

void create_gates(ecs::World& world, const CityMap& city) {
    std::uint32_t ordinal = 0;
    for (const GateInfo& gate : city.gates) {
        world.create_with(GateSite{gate.yard.x, gate.yard.y, gate.yard.width, gate.yard.height,
                                   static_cast<std::uint32_t>(gate.side), gate.cell_count, ordinal},
                          initial_gate_clock(ordinal));
        ++ordinal;
    }
}

bool rect_contains(const WallSite& site, std::uint32_t x, std::uint32_t y) noexcept {
    return x >= site.x && y >= site.y && x < site.x + site.width && y < site.y + site.height;
}

struct CommandScope {
    BlockScratch& scratch;
    const BlockRules& rules;
    RunState& run;
    Budget& budget;
    CommandLedger& ledger;
    FlowState& flow;
    TileAccess tiles;
    ecs::CommandBuffer::Recorder recorder;
};

struct ResetScope {
    CoreState& core_state;
    HordeTally& horde;
    BattleTally& battle;
    GunTally& guns;
    BlastTally& blasts;
    SiegeTally& siege;
};

template <typename Standing>
bool walkers_stand_on(SystemContext& context, Standing& standing, std::uint32_t x, std::uint32_t y) {
    bool found = false;
    const float low_x = static_cast<float>(x) * cell_size;
    const float low_y = static_cast<float>(y) * cell_size;
    standing.for_each_chunk(context, [&](const auto& view) {
        const auto positions = view.template read<Position>();
        for (std::uint32_t row = 0; row < view.size() && !found; ++row) {
            found = positions[row].x >= low_x && positions[row].x < low_x + cell_size && positions[row].y >= low_y &&
                    positions[row].y < low_y + cell_size;
        }
    });
    return found;
}

bool in_a_spawn_area(const CommandScope& scope, std::uint32_t x, std::uint32_t y) noexcept {
    for (const CellRect& area : scope.scratch.spawn_areas) {
        if (rect_holds(area, x, y)) {
            return true;
        }
    }
    return false;
}

template <typename Gates>
void gather_spawn_areas(SystemContext& context, Gates& gates, std::vector<CellRect>& areas) {
    areas.clear();
    gates.for_each_chunk(context, [&areas](const auto& view) {
        const auto sites = view.template read<GateSite>();
        for (std::uint32_t row = 0; row < view.size(); ++row) {
            if (sites[row].side == player_gate_side) {
                areas.push_back(CellRect{sites[row].x, sites[row].y, sites[row].width, sites[row].height});
            }
        }
    });
}

CommandResult place_spawn(CommandScope& scope, const PlayerCommand& command) {
    if (!build_is_open(scope.run)) {
        return CommandResult::wrong_phase;
    }
    if (scope.scratch.spawn_areas.size() >= spawn_point_limit) {
        return CommandResult::no_budget;
    }
    const SiteKind site = unit_site_kind(scope.tiles, scope.scratch.city, command.x, command.y);
    if (site != SiteKind::road) {
        return site == SiteKind::taken ? CommandResult::occupied : CommandResult::outside;
    }
    if ((scope.tiles.cell(command.x, command.y) & flow_direction_mask) == 0) {
        return CommandResult::outside;
    }
    if (near_the_core(scope.scratch.city, command.x, command.y)) {
        return CommandResult::too_close;
    }
    const CellRect area = spawn_yard_around(scope.scratch.city, command.x, command.y);
    if (!lies_in_the_field(scope.scratch.city, area)) {
        return CommandResult::outside;
    }
    if (!yard_can_be_cleared(scope.tiles, scope.scratch.city, area)) {
        return CommandResult::occupied;
    }
    for (const CellRect& other : scope.scratch.spawn_areas) {
        if (rects_overlap(area, other)) {
            return CommandResult::occupied;
        }
    }
    scope.tiles.clear(area, cell_solid);
    scope.recorder.create(GateSite{area.x, area.y, area.width, area.height, player_gate_side,
                                   area.width * area.height, 0},
                          initial_gate_clock(static_cast<std::uint32_t>(scope.scratch.spawn_areas.size())));
    ++scope.ledger.structural_this_tick;
    scope.flow.dirty = 1;
    return CommandResult::accepted;
}

void restore_buildings(CommandScope& scope, const CellRect& area) {
    for (std::uint32_t y = area.y; y < area.y + area.height; ++y) {
        for (std::uint32_t x = area.x; x < area.x + area.width; ++x) {
            if (scope.scratch.city.at(x, y) == CellKind::building) {
                scope.tiles.set(CellRect{x, y, 1, 1}, cell_solid);
            }
        }
    }
    scope.flow.dirty = 1;
}

template <typename Gates>
CommandResult remove_spawn(CommandScope& scope, SystemContext& context, Gates& gates, const PlayerCommand& command) {
    if (!build_is_open(scope.run)) {
        return CommandResult::wrong_phase;
    }
    CommandResult result = CommandResult::nothing_there;
    gates.for_each_chunk(context, [&](const auto& view) {
        const auto sites = view.template read<GateSite>();
        for (std::uint32_t row = 0; row < view.size(); ++row) {
            const CellRect area{sites[row].x, sites[row].y, sites[row].width, sites[row].height};
            if (result == CommandResult::accepted || sites[row].side != player_gate_side ||
                !rect_holds(area, command.x, command.y)) {
                continue;
            }
            scope.recorder.destroy(view.entity(row));
            restore_buildings(scope, area);
            ++scope.ledger.structural_this_tick;
            result = CommandResult::accepted;
        }
    });
    return result;
}

template <typename Standing>
CommandResult place_wall(CommandScope& scope, SystemContext& context, Standing& standing,
                         const PlayerCommand& command, std::uint32_t kind) {
    if (!placing_is_open(scope.run)) {
        return CommandResult::wrong_phase;
    }
    if (scope.budget.walls_used[kind] >= scope.budget.wall_budget[kind]) {
        return CommandResult::no_budget;
    }
    const SiteKind site = unit_site_kind(scope.tiles, scope.scratch.city, command.x, command.y);
    if (site != SiteKind::road) {
        return site == SiteKind::taken ? CommandResult::occupied : CommandResult::outside;
    }
    if (in_a_spawn_area(scope, command.x, command.y)) {
        return CommandResult::occupied;
    }
    if (defence_is_paused(scope.run) && walkers_stand_on(context, standing, command.x, command.y)) {
        return CommandResult::walkers_there;
    }
    scope.tiles.set(CellRect{command.x, command.y, 1, 1}, cell_wall);
    scope.recorder.create(WallSite{command.x, command.y, 1, 1, kind}, Health{wall_definitions[kind].health});
    ++scope.budget.walls_used[kind];
    ++scope.ledger.structural_this_tick;
    scope.flow.dirty = 1;
    return CommandResult::accepted;
}

template <typename Walls>
CommandResult remove_wall(CommandScope& scope, SystemContext& context, Walls& walls, const PlayerCommand& command) {
    if (!build_is_open(scope.run)) {
        return CommandResult::wrong_phase;
    }
    CommandResult result = CommandResult::nothing_there;
    walls.for_each_chunk(context, [&](const auto& view) {
        const auto sites = view.template read<WallSite>();
        for (std::uint32_t row = 0; row < view.size(); ++row) {
            if (result == CommandResult::accepted || !rect_contains(sites[row], command.x, command.y)) {
                continue;
            }
            scope.tiles.clear(CellRect{sites[row].x, sites[row].y, sites[row].width, sites[row].height}, cell_wall);
            scope.recorder.destroy(view.entity(row));
            --scope.budget.walls_used[sites[row].kind];
            ++scope.ledger.structural_this_tick;
            scope.flow.dirty = 1;
            result = CommandResult::accepted;
        }
    });
    return result;
}

template <typename Standing>
CommandResult place_unit(CommandScope& scope, SystemContext& context, Standing& standing,
                         const PlayerCommand& command, std::uint8_t kind) {
    if (!placing_is_open(scope.run)) {
        return CommandResult::wrong_phase;
    }
    if (scope.budget.units_used[kind] >= scope.budget.unit_budget[kind]) {
        return CommandResult::no_budget;
    }
    const SiteKind site = unit_site_kind(scope.tiles, scope.scratch.city, command.x, command.y);
    if (site != SiteKind::road && site != SiteKind::roof) {
        return site_failure(site);
    }
    if (in_a_spawn_area(scope, command.x, command.y)) {
        return CommandResult::occupied;
    }
    if (site == SiteKind::road && defence_is_paused(scope.run) &&
        walkers_stand_on(context, standing, command.x, command.y)) {
        return CommandResult::walkers_there;
    }
    const UnitDefinition& definition = unit_definitions[kind];
    scope.tiles.set(CellRect{command.x, command.y, 1, 1}, cell_unit);
    if (site == SiteKind::roof) {
        scope.recorder.create(UnitSite{command.x, command.y}, UnitKind{kind}, Weapon{}, Target{}, Redeploy{},
                              Health{definition.health}, Rooftop{});
    } else {
        scope.recorder.create(UnitSite{command.x, command.y}, UnitKind{kind}, Weapon{}, Target{}, Redeploy{},
                              Health{definition.health});
        scope.flow.dirty = 1;
    }
    ++scope.budget.units_used[kind];
    ++scope.ledger.structural_this_tick;
    return CommandResult::accepted;
}

template <typename Units>
CommandResult move_unit(CommandScope& scope, SystemContext& context, Units& units, const PlayerCommand& command) {
    if (scope.run.phase == static_cast<std::uint32_t>(Phase::defeat)) {
        return CommandResult::wrong_phase;
    }
    if (!scope.tiles.contains(command.from_x, command.from_y)) {
        return CommandResult::outside;
    }
    const SiteKind destination = unit_site_kind(scope.tiles, scope.scratch.city, command.x, command.y);
    if (destination != SiteKind::road && destination != SiteKind::roof) {
        return site_failure(destination);
    }
    if (in_a_spawn_area(scope, command.x, command.y)) {
        return CommandResult::occupied;
    }
    CommandResult result = CommandResult::nothing_there;
    units.for_each_chunk(context, [&](const auto& view) {
        const auto sites = view.template write<UnitSite>();
        const auto redeploys = view.template write<Redeploy>();
        const auto targets = view.template write<Target>();
        for (std::uint32_t row = 0; row < view.size(); ++row) {
            if (result == CommandResult::accepted || sites[row].x != command.from_x ||
                sites[row].y != command.from_y) {
                continue;
            }
            const bool was_roof = (scope.tiles.cell(command.from_x, command.from_y) & cell_solid) != 0;
            const bool becomes_roof = destination == SiteKind::roof;
            scope.tiles.clear(CellRect{command.from_x, command.from_y, 1, 1}, cell_unit);
            scope.tiles.set(CellRect{command.x, command.y, 1, 1}, cell_unit);
            sites[row] = UnitSite{command.x, command.y};
            targets[row] = Target{};
            if (!build_is_open(scope.run)) {
                redeploys[row] = Redeploy{redeploy_ticks, command.from_x, command.from_y};
            }
            if (was_roof && !becomes_roof) {
                scope.recorder.template remove<Rooftop>(view.entity(row));
                ++scope.ledger.structural_this_tick;
            }
            if (!was_roof && becomes_roof) {
                scope.recorder.template add<Rooftop>(view.entity(row));
                ++scope.ledger.structural_this_tick;
            }
            if (!was_roof || !becomes_roof) {
                scope.flow.dirty = 1;
            }
            result = CommandResult::accepted;
        }
    });
    return result;
}

CommandResult start_defence(CommandScope& scope) {
    if (!placing_is_open(scope.run)) {
        return CommandResult::wrong_phase;
    }
    scope.run.phase = static_cast<std::uint32_t>(Phase::defence);
    return CommandResult::accepted;
}

CommandResult pause_defence(CommandScope& scope) {
    if (!defence_is_running(scope.run) || scope.ledger.autoplay != 0) {
        return CommandResult::wrong_phase;
    }
    scope.run.phase = static_cast<std::uint32_t>(Phase::paused);
    return CommandResult::accepted;
}

template <typename Gates>
CommandResult call_horde(CommandScope& scope, SystemContext& context, Gates& gates, std::uint32_t live_walkers) {
    if (!defence_is_running(scope.run)) {
        return CommandResult::wrong_phase;
    }
    if (scope.rules.stress_walkers > 0) {
        return CommandResult::at_limit;
    }
    const bool player_gates = !scope.scratch.spawn_areas.empty();
    std::uint64_t waiting = 0;
    std::uint64_t active = 0;
    gates.for_each_chunk(context, [&](const auto& view) {
        const auto sites = view.template read<GateSite>();
        const auto clocks = view.template write<GateClock>();
        for (std::uint32_t row = 0; row < view.size(); ++row) {
            if ((sites[row].side == player_gate_side) == player_gates) {
                waiting += clocks[row].queued;
                ++active;
            }
        }
    });
    const std::uint64_t called = static_cast<std::uint64_t>(horde_call_per_gate) * active;
    if (live_walkers + waiting + called > horde_walker_limit) {
        return CommandResult::at_limit;
    }
    gates.for_each_chunk(context, [player_gates](const auto& view) {
        const auto sites = view.template read<GateSite>();
        const auto clocks = view.template write<GateClock>();
        for (std::uint32_t row = 0; row < view.size(); ++row) {
            if ((sites[row].side == player_gate_side) == player_gates) {
                clocks[row].queued += horde_call_per_gate;
            }
        }
    });
    return CommandResult::accepted;
}

template <typename Entities>
void destroy_all(CommandScope& scope, SystemContext& context, Entities& query) {
    query.for_each_chunk(context, [&scope](const auto& view) {
        for (std::uint32_t row = 0; row < view.size(); ++row) {
            scope.recorder.destroy(view.entity(row));
            ++scope.ledger.structural_this_tick;
        }
    });
}

void strip_placements(CommandScope& scope) {
    for (FlowTile* tile : scope.scratch.writable_tiles) {
        for (std::uint8_t& cell : tile->cells) {
            cell = static_cast<std::uint8_t>(cell & ~(cell_wall | cell_unit));
        }
    }
}

void add_command_system(sim::SceneSimulation& simulation, BlockScratch& scratch) {
    BlockScratch* state = &scratch;
    simulation.scheduler()
        .add_system<ControlQuery, TileWriteQuery, WallQuery, UnitEditQuery, GateQuery, CensusQuery,
                    RocketCensusQuery, StandingQuery, Res<BlockRules>, ResMut<RunState>, ResMut<Budget>, ResMut<CommandLedger>,
                    ResMut<FlowState>, ResMut<CoreState>, ResMut<HordeTally>, ResMut<BattleTally>, ResMut<GunTally>,
                    ResMut<BlastTally>, ResMut<SiegeTally>, Commands>(
            simulation.world(), "block_command",
            [state](SystemContext& context, auto& controls, auto& tiles, auto& walls, auto& units, auto& gates,
                    auto& walkers, auto& rockets, auto& standing, auto& rules_param, auto& run_param,
                    auto& budget_param,
                    auto& ledger_param, auto& flow_param, auto& core_param, auto& horde_param, auto& battle_param,
                    auto& guns_param, auto& blasts_param, auto& siege_param, Commands& commands) {
                CommandLedger& ledger = *ledger_param;
                ledger.structural_this_tick = 0;
                std::uint64_t bits = 0;
                controls.for_each_chunk(context, [&bits](const auto& view) {
                    if (view.size() > 0) {
                        bits = view.template read<BlockControl>()[0].bits;
                    }
                });
                const PlayerCommand command = decode_command(bits);
                if (command.serial == ledger.seen_serial || command.kind == CommandKind::none) {
                    return;
                }
                ledger.seen_serial = command.serial;
                ledger.last_kind = static_cast<std::uint32_t>(command.kind);
                const BlockRules& rules = *rules_param;
                gather_spawn_areas(context, gates, state->spawn_areas);
                CommandScope scope{*state,
                                   rules,
                                   *run_param,
                                   *budget_param,
                                   ledger,
                                   *flow_param,
                                   gather_writable_tiles(context, tiles, rules, state->writable_tiles),
                                   commands.outside_iteration()};
                CommandResult result = CommandResult::outside;
                switch (command.kind) {
                case CommandKind::place_wood_wall:
                    result = place_wall(scope, context, standing, command, wood_wall_kind);
                    break;
                case CommandKind::place_brick_wall:
                    result = place_wall(scope, context, standing, command, brick_wall_kind);
                    break;
                case CommandKind::pause_defence:
                    result = pause_defence(scope);
                    break;
                case CommandKind::place_spawn:
                    result = place_spawn(scope, command);
                    break;
                case CommandKind::remove_spawn:
                    result = remove_spawn(scope, context, gates, command);
                    break;
                case CommandKind::remove_wall:
                    result = remove_wall(scope, context, walls, command);
                    break;
                case CommandKind::place_gunner:
                    result = place_unit(scope, context, standing, command, static_cast<std::uint8_t>(gunner_kind));
                    break;
                case CommandKind::place_rocketeer:
                    result = place_unit(scope, context, standing, command, static_cast<std::uint8_t>(rocketeer_kind));
                    break;
                case CommandKind::move_unit:
                    result = move_unit(scope, context, units, command);
                    break;
                case CommandKind::start_defence:
                    result = start_defence(scope);
                    break;
                case CommandKind::new_game: {
                    destroy_all(scope, context, walkers);
                    destroy_all(scope, context, rockets);
                    destroy_all(scope, context, walls);
                    destroy_all(scope, context, units);
                    strip_placements(scope);
                    std::uint32_t ordinal = 0;
                    gates.for_each_chunk(context, [&](const auto& view) {
                        const auto sites = view.template read<GateSite>();
                        const auto clocks = view.template write<GateClock>();
                        for (std::uint32_t row = 0; row < view.size(); ++row) {
                            if (sites[row].side == player_gate_side) {
                                scope.recorder.destroy(view.entity(row));
                                restore_buildings(scope, CellRect{sites[row].x, sites[row].y, sites[row].width,
                                                                  sites[row].height});
                                ++scope.ledger.structural_this_tick;
                                continue;
                            }
                            clocks[row] = initial_gate_clock(ordinal);
                            ++ordinal;
                        }
                    });
                    const ResetScope reset{*core_param, *horde_param, *battle_param,
                                           *guns_param, *blasts_param, *siege_param};
                    reset.core_state = CoreState{};
                    reset.horde = HordeTally{};
                    reset.battle = BattleTally{};
                    reset.guns = GunTally{};
                    reset.blasts = BlastTally{};
                    reset.siege = SiegeTally{};
                    scope.run = RunState{};
                    scope.budget.walls_used = {};
                    scope.budget.units_used = {};
                    scope.flow.dirty = 1;
                    ledger.autoplay = 0;
                    ++ledger.games;
                    result = CommandResult::accepted;
                    break;
                }
                case CommandKind::call_horde:
                    result = call_horde(scope, context, gates,
                                        static_cast<std::uint32_t>(walkers.count(context.world())));
                    break;
                case CommandKind::none:
                case CommandKind::count:
                    break;
                }
                ledger.last_result = static_cast<std::uint32_t>(result);
                if (result == CommandResult::accepted) {
                    ++ledger.accepted;
                } else {
                    ++ledger.rejected;
                }
            });
}

struct GateTurn {
    std::uint32_t ordinal = 0;
    std::uint32_t active_gates = 1;
    std::uint32_t live_walkers = 0;
};

std::uint32_t wave_emission(const BlockRules& rules, const RunState& run, const GateSite& site, GateClock& clock,
                            const GateTurn& turn) noexcept {
    const std::uint32_t gate_cells = site.cells;
    if (rules.stress_walkers > 0) {
        const std::uint32_t deficit =
            rules.stress_walkers > turn.live_walkers ? rules.stress_walkers - turn.live_walkers : 0;
        const std::uint32_t share =
            deficit / turn.active_gates + (turn.ordinal < deficit % turn.active_gates ? 1U : 0U);
        return std::min(share, held_emit_limit(gate_cells));
    }
    if (run.defence_ticks >= clock.next_wave_tick) {
        clock.queued += wave_size_of(clock.wave);
        ++clock.wave;
        clock.next_wave_tick += wave_interval_at(run.defence_ticks);
    }
    const std::uint32_t emitted = std::min(clock.queued, gate_emit_limit(gate_cells));
    clock.queued -= emitted;
    return emitted;
}

std::vector<std::vector<std::uint32_t>> yard_cells_of(const CityMap& city) {
    std::vector<std::vector<std::uint32_t>> yards;
    for (const GateInfo& gate : city.gates) {
        std::vector<std::uint32_t>& cells = yards.emplace_back();
        for (const CellRect& run : gate.runs) {
            for (std::uint32_t x = run.x; x < run.x + run.width; ++x) {
                cells.push_back(static_cast<std::uint32_t>(city.index_of(x, run.y)));
            }
        }
    }
    return yards;
}

CellRect spawn_cell_of(const BlockScratch& scratch, const GateSite& site, core::Pcg32& random) noexcept {
    if (site.side == player_gate_side) {
        return CellRect{site.x, site.y, site.width, site.height};
    }
    const std::vector<std::uint32_t>& cells = scratch.yards[site.slice];
    const std::uint32_t cell = cells[random.bounded(static_cast<std::uint32_t>(cells.size()))];
    return CellRect{cell % scratch.city.columns, cell / scratch.city.columns, 1, 1};
}

void add_gate_system(sim::SceneSimulation& simulation, const BlockScratch& scratch) {
    const BlockScratch* state = &scratch;
    simulation.scheduler().add_system<GateQuery, CensusQuery, Res<BlockRules>, Res<RunState>, ResMut<HordeTally>,
                                      Commands>(
        simulation.world(), "block_gates",
        [state](SystemContext& context, auto& gates, auto& census, auto& rules_param, auto& run_param, auto& tally_param,
           Commands& commands) {
            const BlockRules rules = *rules_param;
            const RunState run = *run_param;
            HordeTally& tally = *tally_param;
            tally.spawned_this_tick = 0;
            if (!defence_is_running(run)) {
                return;
            }
            std::uint32_t player_gates = 0;
            std::uint32_t all_gates = 0;
            gates.for_each_chunk(context, [&](const auto& view) {
                const auto sites = view.template read<GateSite>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    player_gates += sites[row].side == player_gate_side ? 1U : 0U;
                    ++all_gates;
                }
            });
            GateTurn turn;
            turn.active_gates = std::max(player_gates > 0 ? player_gates : all_gates, 1U);
            turn.live_walkers = static_cast<std::uint32_t>(census.count(context.world()));
            gates.for_each_chunk(context, [&](const auto& view) {
                const auto sites = view.template read<GateSite>();
                const auto clocks = view.template write<GateClock>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    const GateSite& site = sites[row];
                    if ((site.side == player_gate_side) != (player_gates > 0)) {
                        continue;
                    }
                    const std::uint32_t wave = clocks[row].wave;
                    const std::uint32_t emitted = wave_emission(rules, run, site, clocks[row], turn);
                    ++turn.ordinal;
                    if (emitted == 0) {
                        continue;
                    }
                    core::Pcg32 random = context.random(view.entity(row));
                    auto recorder = commands.at(view, row);
                    for (std::uint32_t index = 0; index < emitted; ++index) {
                        const std::uint8_t kind =
                            rules.stress_walkers > 0 ? pick_held_kind(random) : pick_walker_kind(random, wave);
                        const WalkerDefinition& definition = walker_definitions[kind];
                        const CellRect area = spawn_cell_of(*state, site, random);
                        const float left = static_cast<float>(area.x) * cell_size + definition.radius;
                        const float right = static_cast<float>(area.x + area.width) * cell_size - definition.radius;
                        const float top = static_cast<float>(area.y) * cell_size + definition.radius;
                        const float bottom = static_cast<float>(area.y + area.height) * cell_size - definition.radius;
                        const float x = random.next_float_range(left, right);
                        const float y = random.next_float_range(top, bottom);
                        recorder.create(Position{x, y}, Velocity{}, WalkerKind{kind}, Health{definition.health}, Mood{});
                    }
                    tally.spawned += emitted;
                    tally.spawned_this_tick += emitted;
                }
            });
        });
}

void add_flow_system(sim::SceneSimulation& simulation, BlockScratch& scratch) {
    BlockScratch* state = &scratch;
    simulation.scheduler().add_system<TileWriteQuery, WayWriteQuery, ResMut<FlowState>, Res<BlockRules>>(
        simulation.world(), "block_flow",
        [state](SystemContext& context, auto& tiles, auto& ways, auto& flow_param, auto& rules_param) {
            FlowState& flow = *flow_param;
            if (flow.dirty == 0) {
                return;
            }
            const BlockRules rules = *rules_param;
            static_cast<void>(gather_writable_tiles(context, tiles, rules, state->writable_tiles));
            FlowField& field = state->field;
            load_field_flags(field, state->writable_tiles, rules);
            field.rebuild_parallel(rules.costs, context.task_context(), context.job_label());
            for (std::uint32_t tile = 0; tile < state->writable_tiles.size(); ++tile) {
                *state->writable_tiles[tile] =
                    tile_from_cells(field.cells(), rules.columns, rules.rows, tile % rules.tiles_x,
                                    tile / rules.tiles_x);
            }
            state->writable_ways.assign(state->writable_tiles.size(), nullptr);
            ways.for_each_chunk(context, [state](const auto& view) {
                const auto indices = view.template read<TileIndex>();
                WayTile* way_tiles = view.template write<WayTile>().data();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    state->writable_ways[indices[row].value] = way_tiles + row;
                }
            });
            FlowField& way_field = state->way_field;
            const bool walls_cost_more = rules.patience_units > 0 && rules.way_wall_penalty > rules.costs.wall_penalty;
            if (walls_cost_more) {
                way_field.resize(rules.columns, rules.rows);
                load_field_flags(way_field, state->writable_tiles, rules);
                FlowCosts way_costs = rules.costs;
                way_costs.wall_penalty = rules.way_wall_penalty;
                way_field.rebuild_parallel(way_costs, context.task_context(), context.job_label());
            }
            const FlowField& source = walls_cost_more ? way_field : field;
            for (std::uint32_t tile = 0; tile < state->writable_ways.size(); ++tile) {
                *state->writable_ways[tile] = ways_of(tile_from_cells(source.cells(), rules.columns, rules.rows,
                                                                      tile % rules.tiles_x, tile / rules.tiles_x));
            }
            flow.dirty = 0;
            ++flow.rebuilds;
        });
}

std::uint32_t size_chunk_bases(HordeFrame& frame, const ecs::World& world,
                               const std::vector<ecs::QueryChunk>& chunks) {
    frame.chunk_base.assign(world.archetype_count(), std::vector<std::uint32_t>{});
    std::uint32_t total = 0;
    for (const ecs::QueryChunk& chunk : chunks) {
        std::vector<std::uint32_t>& bases = frame.chunk_base[chunk.archetype];
        if (bases.size() <= chunk.chunk) {
            bases.resize(static_cast<std::size_t>(chunk.chunk) + 1, 0);
        }
        bases[chunk.chunk] = total;
        total += world.archetype(chunk.archetype).chunk_size(chunk.chunk);
    }
    return total;
}

void add_grid_system(sim::SceneSimulation& simulation, BlockScratch& scratch) {
    HordeFrame* frame = &scratch.frame;
    simulation.scheduler().add_system<GridQuery, ResMut<GridStamp>>(
        simulation.world(), "block_grid", [frame](SystemContext& context, auto& query, auto& stamp) {
            const std::vector<ecs::QueryChunk> chunks = query.chunks(context.world());
            const std::uint32_t total = size_chunk_bases(*frame, context.world(), chunks);
            frame->positions.resize(total);
            frame->velocities.resize(total);
            frame->radii.resize(total);
            frame->entities.resize(total);
            frame->damage.resize(total);
            frame->mood_bits.resize(total);
            frame->held.assign(total, 0);
            frame->stuck_now.assign(total, 0);
            STRATA_ASSERT_MSG(total <= slot_item_mask, "the horde slots address at most 2 to the 24 walkers");
            frame->item_of_entity.resize(context.world().entity_table().records().size());
            query.for_each_chunk_parallel(context, [frame](const auto& view) {
                const std::uint32_t base = frame->chunk_base[view.archetype_index()][view.chunk_index()];
                const auto positions = view.template read<Position>();
                const auto velocities = view.template read<Velocity>();
                const auto kinds = view.template read<WalkerKind>();
                const auto moods = view.template read<Mood>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    const ecs::Entity entity = view.entity(row);
                    frame->mood_bits[base + row] = (moods[row].stuck > 0 ? slot_stuck_bit : 0U) |
                                                   (moods[row].going_around != 0 ? slot_around_bit : 0U);
                    frame->positions[base + row] = core::Vec2{positions[row].x, positions[row].y};
                    frame->velocities[base + row] = core::Vec2{velocities[row].x, velocities[row].y};
                    frame->radii[base + row] = walker_definitions[kinds[row].id].radius;
                    frame->entities[base + row] = entity;
                    frame->damage[base + row] = 0;
                    frame->item_of_entity[entity.index] = base + row;
                }
            });
            frame->grid.build_parallel(frame->positions, std::min(sim::grid_range_count_for(total), horde_grid_ranges),
                                       context.task_context(),
                                       context.job_label());
            const std::span<const std::uint32_t> sorted = frame->grid.sorted_items();
            frame->slots.resize(total);
            jobs::parallel_for(
                context.task_context(), jobs::IndexRange{0, total}, slot_fill_grain,
                [frame, sorted](jobs::IndexRange leaf, std::uint32_t) {
                    for (std::size_t slot = leaf.begin; slot < leaf.end; ++slot) {
                        const std::uint32_t item = sorted[slot];
                        frame->slots[slot] =
                            HordeSlot{frame->positions[item], frame->radii[item], item | frame->mood_bits[item]};
                    }
                },
                context.job_label());
            stamp->tick = context.tick();
        });
}

FieldMarch field_march_of(const CityMap& city) {
    FieldMarch march;
    march.wall_x = static_cast<float>(city.rampart.x) * cell_size;
    march.wall_column = city.rampart.x;
    const std::vector<std::uint32_t> distances = walking_distances_to_core(city);
    for (const CellRect& entrance : city.entrances) {
        Mouth& mouth = march.mouths[march.count];
        mouth.low_y = static_cast<float>(entrance.y) * cell_size + lane_margin;
        mouth.high_y = static_cast<float>(entrance.y + entrance.height) * cell_size - lane_margin;
        mouth.row = entrance.y + entrance.height / 2;
        mouth.inner =
            static_cast<float>(distances[city.index_of(entrance.x + entrance.width, mouth.row)]) * cell_size;
        ++march.count;
    }
    return march;
}

constexpr bool flow_leads_east(std::uint32_t direction) noexcept {
    return direction == 2 || direction == 5 || direction == 6;
}

FieldMarch march_through_open_mouths(const FieldMarch& march, const TileTable& tiles) {
    FieldMarch live = march;
    std::uint32_t open = 0;
    for (std::uint32_t index = 0; index < live.count; ++index) {
        Mouth& mouth = live.mouths[index];
        mouth.open = flow_leads_east(tiles.at(live.wall_column - 1, mouth.row) & flow_direction_mask);
        open += mouth.open ? 1U : 0U;
    }
    if (open == 0) {
        for (std::uint32_t index = 0; index < live.count; ++index) {
            live.mouths[index].open = true;
        }
    }
    return live;
}

void add_steer_system(sim::SceneSimulation& simulation, BlockScratch& scratch) {
    BlockScratch* state = &scratch;
    simulation.scheduler().add_system<SteerQuery, TileReadQuery, WayReadQuery, Res<GridStamp>, Res<BlockRules>,
                                      Res<RunState>>(
        simulation.world(), "block_steer",
        [state](SystemContext& context, auto& walkers, auto& tiles, auto& ways, auto&, auto& rules_param,
                auto& run_param) {
            if (!defence_is_running(*run_param)) {
                return;
            }
            const TileTable table = gather_tiles(context, tiles, *rules_param, state->steer_tiles);
            const WayTable way_table = gather_ways(context, ways, *rules_param, state->steer_ways);
            HordeFrame& frame = state->frame;
            const FieldMarch march = march_through_open_mouths(state->march, table);
            walkers.for_each_chunk_parallel(context, [&frame, table, way_table, march](const auto& view) {
                const std::uint32_t base = frame.chunk_base[view.archetype_index()][view.chunk_index()];
                const auto velocities = view.template write<Velocity>();
                const auto kinds = view.template read<WalkerKind>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    const Steering steering =
                        steer_walker(frame, table, way_table, march, base + row, walker_definitions[kinds[row].id],
                                     core::Vec2{velocities[row].x, velocities[row].y});
                    velocities[row] = Velocity{steering.velocity.x, steering.velocity.y};
                    frame.held[base + row] = steering.held ? 1 : 0;
                }
            });
        });
}

void add_aim_system(sim::SceneSimulation& simulation, BlockScratch& scratch) {
    BlockScratch* state = &scratch;
    simulation.scheduler().add_system<UnitAimQuery, TileReadQuery, Res<GridStamp>, Res<BlockRules>, Res<RunState>,
                                      ResMut<GunTally>, Commands>(
        simulation.world(), "block_aim",
        [state](SystemContext& context, auto& units, auto& tiles, auto&, auto& rules_param, auto& run_param,
                auto& tally_param, Commands& commands) {
            HordeFrame& frame = state->frame;
            GunTally& tally = *tally_param;
            frame.gun_hits.clear();
            tally.rockets_this_tick = 0;
            tally.hits_this_tick = 0;
            if (!defence_is_running(*run_param)) {
                return;
            }
            const BlockRules rules = *rules_param;
            const TileTable table = gather_tiles(context, tiles, rules, state->aim_tiles);
            const core::Vec2 core_position{rules.core_x, rules.core_y};
            const std::uint64_t tick = context.tick();
            units.for_each_chunk(context, [&](const auto& view) {
                const auto weapons = view.template write<Weapon>();
                const auto targets = view.template write<Target>();
                const auto redeploys = view.template write<Redeploy>();
                const auto kinds = view.template read<UnitKind>();
                const auto sites = view.template read<UnitSite>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    Weapon& weapon = weapons[row];
                    Target& target = targets[row];
                    weapon.flash -= weapon.flash > 0 ? 1U : 0U;
                    weapon.cooldown -= weapon.cooldown > 0 ? 1U : 0U;
                    if (redeploys[row].ticks > 0) {
                        --redeploys[row].ticks;
                        continue;
                    }
                    const UnitDefinition& definition = unit_definitions[kinds[row].id];
                    const core::Vec2 origin = cell_center(sites[row].x, sites[row].y);
                    const bool rooftop = (table.at(sites[row].x, sites[row].y) & cell_solid) != 0;
                    if (definition.blast_radius > 0.0F) {
                        if (weapon.cooldown > 0) {
                            continue;
                        }
                        const CrowdAim aim = densest_crowd(frame, definition, origin, state->crowd_bins);
                        if (aim.walkers == 0) {
                            continue;
                        }
                        const Rocket rocket = launch_rocket(origin, aim.point, aim.velocity, definition, kinds[row].id);
                        weapon.cooldown = definition.cooldown_ticks;
                        weapon.flash = flash_ticks;
                        target.x = rocket.target_x;
                        target.y = rocket.target_y;
                        commands.at(view, row).create(Position{origin.x, origin.y}, rocket);
                        ++tally.rockets_fired;
                        ++tally.rockets_this_tick;
                        continue;
                    }
                    if ((tick + view.entity(row).index) % retarget_period == 0) {
                        const TargetChoice choice =
                            choose_target(frame, table, definition, origin, core_position, rooftop);
                        target.entity = choice.item == no_item ? ecs::null_entity : frame.entities[choice.item];
                    }
                    if (weapon.cooldown > 0 || target.entity.is_null()) {
                        continue;
                    }
                    const std::uint32_t item = item_of_entity(frame, target.entity);
                    if (item == no_item) {
                        target.entity = ecs::null_entity;
                        continue;
                    }
                    const core::Vec2 position = frame.positions[item];
                    const float distance_squared = core::length_squared(position - origin);
                    const bool in_range = distance_squared <= definition.range * definition.range &&
                                          distance_squared >= definition.minimum_range * definition.minimum_range;
                    if (!in_range || (definition.needs_line_of_sight &&
                                      !line_of_fire_is_clear(table, origin, position, rooftop))) {
                        target.entity = ecs::null_entity;
                        continue;
                    }
                    weapon.cooldown = definition.cooldown_ticks;
                    weapon.flash = flash_ticks;
                    target.x = position.x;
                    target.y = position.y;
                    frame.gun_hits.push_back(Hit{item, definition.damage});
                    ++tally.shots;
                    ++tally.hits_this_tick;
                }
            });
        });
}

void add_rocket_system(sim::SceneSimulation& simulation, BlockScratch& scratch) {
    BlockScratch* state = &scratch;
    simulation.scheduler().add_system<RocketQuery, Res<GridStamp>, Res<RunState>, ResMut<BlastTally>, Commands>(
        simulation.world(), "block_rockets",
        [state](SystemContext& context, auto& rockets, auto&, auto& run_param, auto& tally_param,
                Commands& commands) {
            HordeFrame& frame = state->frame;
            BlastTally& tally = *tally_param;
            frame.blast_hits.clear();
            tally.detonations_this_tick = 0;
            tally.hits_this_tick = 0;
            if (!defence_is_running(*run_param)) {
                return;
            }
            std::vector<std::uint32_t>& counts = state->blast_counts;
            counts.assign(rockets.chunks(context.world()).size(), 0);
            const HordeFrame& crowd = frame;
            rockets.collect_chunks(context, frame.blast_outputs, frame.blast_hits,
                                   [&crowd, &counts, &commands](const auto& view, std::vector<Hit>& out) {
                                       const auto positions = view.template write<Position>();
                                       const auto flights = view.template write<Rocket>();
                                       std::uint32_t detonations = 0;
                                       for (std::uint32_t row = 0; row < view.size(); ++row) {
                                           Rocket& rocket = flights[row];
                                           positions[row].x += rocket.velocity_x * tick_seconds;
                                           positions[row].y += rocket.velocity_y * tick_seconds;
                                           rocket.fuse -= rocket.fuse > 0 ? 1U : 0U;
                                           if (rocket.fuse > 0) {
                                               continue;
                                           }
                                           const UnitDefinition& definition = unit_definitions[rocket.kind];
                                           const core::Vec2 center{rocket.target_x, rocket.target_y};
                                           crowd.grid.visit_radius(
                                               center, definition.blast_radius,
                                               [&](std::uint32_t item, core::Vec2 position) {
                                                   out.push_back(Hit{
                                                       item, blast_damage(definition, core::distance(center, position))});
                                               });
                                           commands.at(view, row).destroy(view.entity(row));
                                           ++detonations;
                                       }
                                       counts[view.chunk_ordinal()] = detonations;
                                   });
            for (const std::uint32_t count : counts) {
                tally.detonations_this_tick += count;
            }
            tally.detonations += tally.detonations_this_tick;
            tally.hits_this_tick = static_cast<std::uint32_t>(frame.blast_hits.size());
        });
}

void add_move_system(sim::SceneSimulation& simulation, BlockScratch& scratch) {
    BlockScratch* state = &scratch;
    simulation.scheduler().add_system<HurtQuery, MoveQuery, MoodQuery, TileReadQuery, WayReadQuery,
                                      ResMut<CoreState>, ResMut<BattleTally>, Res<GunTally>, Res<BlastTally>,
                                      Res<BlockRules>, Res<RunState>, Commands>(
        simulation.world(), "block_move",
        [state](SystemContext& context, auto& hurt, auto& walkers, auto& moods, auto& tiles, auto& ways,
                auto& core_param, auto& battle_param, auto&, auto&, auto& rules_param, auto& run_param,
                Commands& commands) {
            HordeFrame& frame = state->frame;
            CoreState& core_state = *core_param;
            BattleTally& battle = *battle_param;
            frame.attacks.clear();
            core_state.arrivals_this_tick = 0;
            battle.kills_this_tick = 0;
            battle.attacks_this_tick = 0;
            battle.pressing = 0;
            if (!defence_is_running(*run_param)) {
                return;
            }
            for (const Hit& hit : frame.gun_hits) {
                frame.damage[hit.item] += hit.damage;
            }
            for (const Hit& hit : frame.blast_hits) {
                frame.damage[hit.item] += hit.damage;
            }
            const HordeFrame& crowd = frame;
            if (!frame.gun_hits.empty() || !frame.blast_hits.empty()) {
                battle.kills_this_tick = hurt.reduce_chunks(
                    context, 0U,
                    [&crowd, &commands](const auto& view) {
                        const std::uint32_t base = crowd.chunk_base[view.archetype_index()][view.chunk_index()];
                        const auto healths = view.template write<Health>();
                        std::uint32_t kills = 0;
                        for (std::uint32_t row = 0; row < view.size(); ++row) {
                            const std::int32_t damage = crowd.damage[base + row];
                            if (damage == 0 || healths[row].points <= 0) {
                                continue;
                            }
                            healths[row].points -= damage;
                            if (healths[row].points <= 0) {
                                commands.at(view, row).destroy(view.entity(row));
                                ++kills;
                            }
                        }
                        return kills;
                    },
                    [](std::uint32_t left, const std::uint32_t& right) { return left + right; });
                battle.kills += battle.kills_this_tick;
            }
            const BlockRules rules = *rules_param;
            const TileTable table = gather_tiles(context, tiles, rules, state->move_tiles);
            const std::uint64_t tick = context.tick();
            std::vector<MoveCounters>& counters = frame.move_counters;
            counters.assign(walkers.chunks(context.world()).size(), MoveCounters{});
            walkers.collect_chunks(
                context, frame.attack_outputs, frame.attacks,
                [table, tick, &counters, &commands, &frame](const auto& view, std::vector<Attack>& out) {
                    const std::uint32_t base = frame.chunk_base[view.archetype_index()][view.chunk_index()];
                    const auto positions = view.template write<Position>();
                    const auto velocities = view.template read<Velocity>();
                    const auto kinds = view.template read<WalkerKind>();
                    const auto healths = view.template read<Health>();
                    MoveCounters local;
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        if (healths[row].points <= 0) {
                            continue;
                        }
                        const WalkerDefinition& definition = walker_definitions[kinds[row].id];
                        const core::Vec2 before{positions[row].x, positions[row].y};
                        const MoveOutcome outcome =
                            move_walker(table, before, core::Vec2{velocities[row].x, velocities[row].y},
                                        definition.radius);
                        positions[row] = Position{outcome.position.x, outcome.position.y};
                        const float stalled_step = definition.speed * tick_seconds * stalled_step_fraction;
                        const bool stalled =
                            core::length_squared(outcome.position - before) < stalled_step * stalled_step;
                        frame.stuck_now[base + row] =
                            outcome.pressed_cell != no_cell || (stalled && frame.held[base + row] != 0) ? 1 : 0;
                        if (outcome.arrived) {
                            commands.at(view, row).destroy(view.entity(row));
                            local.core_damage += definition.core_damage;
                            ++local.arrivals;
                            continue;
                        }
                        if (outcome.pressed_cell == no_cell) {
                            continue;
                        }
                        ++local.pressing;
                        if ((tick + view.entity(row).index) % attack_period == 0) {
                            out.push_back(Attack{outcome.pressed_cell, definition.wall_damage});
                        }
                    }
                    counters[view.chunk_ordinal()] = local;
                });
            MoveCounters total;
            for (const MoveCounters& partial : counters) {
                total.core_damage += partial.core_damage;
                total.arrivals += partial.arrivals;
                total.pressing += partial.pressing;
            }
            battle.pressing = total.pressing;
            battle.peak_pressing = std::max(battle.peak_pressing, total.pressing);
            battle.attacks_this_tick = static_cast<std::uint32_t>(frame.attacks.size());
            core_state.arrivals_this_tick = total.arrivals;
            core_state.breaches += total.arrivals;
            if (rules.stress_walkers == 0) {
                core_state.health = std::max(core_state.health - total.core_damage, 0);
            }
            if (rules.patience_units == 0 || tick % mood_period != 0) {
                return;
            }
            const WayTable way_table = gather_ways(context, ways, rules, state->mood_ways);
            const HordeFrame& seen = frame;
            moods.for_each_chunk_parallel(context, [table, way_table, rules, &seen](const auto& view) {
                const std::uint32_t base = seen.chunk_base[view.archetype_index()][view.chunk_index()];
                const auto walker_moods = view.template write<Mood>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    Mood& mood = walker_moods[row];
                    if (mood.going_around != 0) {
                        continue;
                    }
                    if (seen.stuck_now[base + row] != 0) {
                        mood.stuck = std::min<std::uint16_t>(static_cast<std::uint16_t>(mood.stuck + 1), deepest_mood);
                    } else if (mood.stuck > 0) {
                        --mood.stuck;
                    }
                    if (mood.stuck < patience_of(view.entity(row).index, rules.patience_units)) {
                        continue;
                    }
                    const core::Vec2 position = seen.positions[base + row];
                    const std::uint32_t column = table.column_of(position.x);
                    const std::uint32_t cell_row = table.row_of(position.y);
                    const std::uint32_t way = way_table.at(column, cell_row);
                    if (way != 0 && way != (table.at(column, cell_row) & flow_direction_mask)) {
                        mood = Mood{0, 1};
                    }
                }
            });
        });
}

void add_siege_system(sim::SceneSimulation& simulation, BlockScratch& scratch) {
    BlockScratch* state = &scratch;
    simulation.scheduler().add_system<WallHealthQuery, UnitHealthQuery, TileWriteQuery, Res<BattleTally>,
                                      ResMut<SiegeTally>, ResMut<FlowState>, Res<BlockRules>, Commands>(
        simulation.world(), "block_siege",
        [state](SystemContext& context, auto& walls, auto& units, auto& tiles, auto&, auto& siege_param,
                auto& flow_param, auto& rules_param, Commands& commands) {
            SiegeTally& siege = *siege_param;
            siege.lost_this_tick = 0;
            const HordeFrame& frame = state->frame;
            if (frame.attacks.empty()) {
                return;
            }
            const BlockRules rules = *rules_param;
            std::vector<std::int32_t>& damage = state->frame.siege_damage;
            damage.resize(static_cast<std::size_t>(rules.columns) * rules.rows, 0);
            state->touched_cells.clear();
            for (const Attack& attack : frame.attacks) {
                if (damage[attack.cell] == 0) {
                    state->touched_cells.push_back(attack.cell);
                }
                damage[attack.cell] += attack.damage;
            }
            siege.attacks_applied += static_cast<std::uint32_t>(frame.attacks.size());
            state->cleared_sites.clear();
            walls.for_each_chunk(context, [&](const auto& view) {
                const auto sites = view.template read<WallSite>();
                const auto healths = view.template write<Health>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    const WallSite& site = sites[row];
                    std::int32_t taken = 0;
                    for (std::uint32_t y = site.y; y < site.y + site.height; ++y) {
                        for (std::uint32_t x = site.x; x < site.x + site.width; ++x) {
                            taken += damage[static_cast<std::size_t>(y) * rules.columns + x];
                        }
                    }
                    if (taken == 0 || healths[row].points <= 0) {
                        continue;
                    }
                    healths[row].points -= taken;
                    if (healths[row].points <= 0) {
                        commands.at(view, row).destroy(view.entity(row));
                        state->cleared_sites.push_back(CellRect{site.x, site.y, site.width, site.height});
                        ++siege.walls_lost;
                        ++siege.lost_this_tick;
                    }
                }
            });
            units.for_each_chunk(context, [&](const auto& view) {
                const auto sites = view.template read<UnitSite>();
                const auto healths = view.template write<Health>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    const std::int32_t taken = damage[static_cast<std::size_t>(sites[row].y) * rules.columns + sites[row].x];
                    if (taken == 0 || healths[row].points <= 0) {
                        continue;
                    }
                    healths[row].points -= taken;
                    if (healths[row].points <= 0) {
                        commands.at(view, row).destroy(view.entity(row));
                        state->cleared_sites.push_back(CellRect{sites[row].x, sites[row].y, 1, 1});
                        ++siege.units_lost;
                        ++siege.lost_this_tick;
                    }
                }
            });
            for (const std::uint32_t cell : state->touched_cells) {
                damage[cell] = 0;
            }
            if (state->cleared_sites.empty()) {
                return;
            }
            const TileAccess access = gather_writable_tiles(context, tiles, rules, state->writable_tiles);
            for (const CellRect& site : state->cleared_sites) {
                access.clear(site, cell_wall | cell_unit);
            }
            flow_param->dirty = 1;
        });
}

void add_referee_system(sim::SceneSimulation& simulation) {
    simulation.scheduler().add_system<CensusQuery, ResMut<RunState>, Res<CoreState>, Res<HordeTally>,
                                      Res<BattleTally>, Res<GunTally>, Res<BlastTally>, Res<SiegeTally>,
                                      Res<CommandLedger>>(
        simulation.world(), "block_referee",
        [](SystemContext& context, auto& census, auto& run_param, auto& core_param, auto& horde, auto& battle,
           auto& guns, auto& blasts, auto& siege, auto& ledger) {
            RunState& run = *run_param;
            run.live_walkers = static_cast<std::uint32_t>(census.count(context.world()));
            run.peak_walkers = std::max(run.peak_walkers, run.live_walkers);
            run.structural_changes = static_cast<std::uint32_t>(horde->spawned_this_tick) +
                                     core_param->arrivals_this_tick + battle->kills_this_tick +
                                     guns->rockets_this_tick + blasts->detonations_this_tick +
                                     siege->lost_this_tick + ledger->structural_this_tick;
            run.structural_total += run.structural_changes;
            if (!defence_is_running(run)) {
                return;
            }
            ++run.defence_ticks;
            if (core_param->health <= 0) {
                run.phase = static_cast<std::uint32_t>(Phase::defeat);
            }
        });
}

template <typename Visit>
void for_each_stored_chunk(const ecs::World& world, Visit&& visit) {
    for (std::size_t index = 0; index < world.archetype_count(); ++index) {
        const ecs::Archetype& archetype = world.archetype(index);
        for (std::uint32_t chunk = 0; chunk < archetype.chunk_count(); ++chunk) {
            visit(archetype, chunk);
        }
    }
}

const BlockScratch* scratch_of(const sim::SceneSimulation& simulation) noexcept {
    return static_cast<const BlockScratch*>(simulation.scratch());
}

}

std::uint64_t encode_command(const PlayerCommand& command) noexcept {
    return (static_cast<std::uint64_t>(command.kind) & kind_mask) |
           ((static_cast<std::uint64_t>(command.x) & cell_mask) << x_shift) |
           ((static_cast<std::uint64_t>(command.y) & cell_mask) << y_shift) |
           ((static_cast<std::uint64_t>(command.from_x) & cell_mask) << from_x_shift) |
           ((static_cast<std::uint64_t>(command.from_y) & cell_mask) << from_y_shift) |
           ((static_cast<std::uint64_t>(command.serial) & cell_mask) << serial_shift);
}

PlayerCommand decode_command(std::uint64_t bits) noexcept {
    PlayerCommand command;
    const std::uint64_t kind = bits & kind_mask;
    command.kind = kind < static_cast<std::uint64_t>(CommandKind::count) ? static_cast<CommandKind>(kind)
                                                                         : CommandKind::none;
    command.x = static_cast<std::uint32_t>((bits >> x_shift) & cell_mask);
    command.y = static_cast<std::uint32_t>((bits >> y_shift) & cell_mask);
    command.from_x = static_cast<std::uint32_t>((bits >> from_x_shift) & cell_mask);
    command.from_y = static_cast<std::uint32_t>((bits >> from_y_shift) & cell_mask);
    command.serial = static_cast<std::uint32_t>((bits >> serial_shift) & cell_mask);
    return command;
}

sim::ComponentEdit command_edit(std::uint64_t bits) noexcept {
    sim::ComponentEdit edit;
    edit.entity = control_entity();
    edit.component = 0;
    edit.offset = static_cast<std::uint32_t>(offsetof(BlockControl, bits));
    edit.type = ecs::FieldType::u64;
    edit.bits = bits;
    return edit;
}

std::uint64_t control_bits(const sim::SceneSimulation& simulation) noexcept {
    const ecs::World& world = simulation.world();
    if (!world.alive(control_entity()) || !world.has_id(control_entity(), 0)) {
        return 0;
    }
    BlockControl control;
    std::memcpy(&control, world.get_bytes(control_entity(), 0), sizeof(control));
    return control.bits;
}

std::uint32_t stress_map_cells(std::uint32_t stress_walkers) noexcept {
    std::uint32_t side = tile_side;
    while (side < maximum_map_cells &&
           static_cast<std::uint64_t>(side) * side < static_cast<std::uint64_t>(stress_walkers) * stress_cells_per_walker) {
        side += tile_side;
    }
    return stress_walkers == 0 ? 0 : side;
}

std::uint32_t scaled_budget(std::uint32_t budget, std::uint32_t stress_walkers) noexcept {
    const std::uint64_t walkers = std::max(stress_walkers, walkers_per_budget);
    return static_cast<std::uint32_t>(budget * walkers / walkers_per_budget);
}

BlockParameters parameters_from_config(const sim::SceneConfig& config) {
    const auto value_at = [&config](std::size_t index) {
        return index < config.parameters.size() ? config.parameters[index] : parameters[index].default_value;
    };
    BlockParameters result;
    result.city.map_cells = static_cast<std::uint32_t>(value_at(0));
    result.city.block_min = static_cast<std::uint32_t>(value_at(1));
    result.city.block_max = static_cast<std::uint32_t>(value_at(2));
    result.city.gate_count = static_cast<std::uint32_t>(value_at(3));
    result.city.entrance_count = static_cast<std::uint32_t>(value_at(11));
    result.city = clamp_city_parameters(result.city);
    const auto count_at = [&value_at](std::size_t index) {
        return static_cast<std::uint32_t>(std::clamp(value_at(index), 0.0, parameters[index].max_value));
    };
    result.wall_budget = {count_at(4), count_at(8)};
    result.unit_budget = {count_at(5), count_at(9)};
    result.autoplay = value_at(6) != 0.0;
    result.wall_detour_cells = static_cast<std::uint32_t>(std::clamp(value_at(7), 0.0, parameters[7].max_value));
    result.patience_seconds = static_cast<std::uint32_t>(std::clamp(value_at(10), 0.0, parameters[10].max_value));
    result.stress_walkers = std::min(config.entity_count, maximum_stress_walkers);
    for (std::uint32_t& budget : result.wall_budget) {
        budget = scaled_budget(budget, result.stress_walkers);
    }
    for (std::uint32_t& budget : result.unit_budget) {
        budget = scaled_budget(budget, result.stress_walkers);
    }
    result.city.map_cells = std::max(result.city.map_cells, stress_map_cells(result.stress_walkers));
    return result;
}

Summary summarize(const sim::SceneSimulation& simulation) {
    Summary summary;
    const ecs::World& world = simulation.world();
    const RunState* run = world.resource<RunState>();
    const CoreState* core_state = world.resource<CoreState>();
    const HordeTally* horde = world.resource<HordeTally>();
    const BattleTally* battle = world.resource<BattleTally>();
    const GunTally* guns = world.resource<GunTally>();
    const FlowState* flow = world.resource<FlowState>();
    const BlockRules* rules = world.resource<BlockRules>();
    const Budget* budget = world.resource<Budget>();
    const CommandLedger* ledger = world.resource<CommandLedger>();
    if (run == nullptr || core_state == nullptr || horde == nullptr || battle == nullptr || guns == nullptr ||
        flow == nullptr || rules == nullptr || budget == nullptr || ledger == nullptr) {
        return summary;
    }
    summary.phase = static_cast<Phase>(run->phase);
    summary.defence_ticks = run->defence_ticks;
    summary.core_health = core_state->health;
    summary.peak_walkers = run->peak_walkers;
    summary.spawned = horde->spawned;
    summary.breaches = core_state->breaches;
    summary.kills = battle->kills;
    summary.pressing = battle->pressing;
    summary.peak_pressing = battle->peak_pressing;
    summary.structural_changes = run->structural_changes;
    summary.structural_total = run->structural_total;
    summary.flow_rebuilds = flow->rebuilds;
    summary.gates = rules->gate_count;
    summary.wall_budget_by_kind = budget->wall_budget;
    summary.walls_used_by_kind = budget->walls_used;
    summary.unit_budget_by_kind = budget->unit_budget;
    summary.units_used_by_kind = budget->units_used;
    for (std::uint32_t kind = 0; kind < wall_kind_count; ++kind) {
        summary.wall_budget += budget->wall_budget[kind];
        summary.walls_used += budget->walls_used[kind];
    }
    for (std::uint32_t kind = 0; kind < unit_kind_count; ++kind) {
        summary.unit_budget += budget->unit_budget[kind];
        summary.units_used += budget->units_used[kind];
    }
    summary.shots = guns->shots;
    summary.rockets_fired = guns->rockets_fired;
    summary.commands_accepted = ledger->accepted;
    summary.commands_rejected = ledger->rejected;
    summary.last_result = static_cast<CommandResult>(ledger->last_result);
    summary.autoplay = ledger->autoplay != 0;
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        for (const WalkerKind& kind : ecs::read_column<WalkerKind>(world, archetype, chunk)) {
            ++summary.walkers_by_kind[kind.id];
            ++summary.walkers;
        }
        for (const Mood& mood : ecs::read_column<Mood>(world, archetype, chunk)) {
            summary.going_around += mood.going_around != 0 ? 1U : 0U;
        }
        for (const UnitKind& kind : ecs::read_column<UnitKind>(world, archetype, chunk)) {
            ++summary.units_by_kind[kind.id];
            ++summary.units;
        }
        for (const GateSite& site : ecs::read_column<GateSite>(world, archetype, chunk)) {
            summary.spawn_points += site.side == player_gate_side ? 1U : 0U;
        }
        summary.walls += static_cast<std::uint32_t>(ecs::read_column<WallSite>(world, archetype, chunk).size());
        summary.rockets += static_cast<std::uint32_t>(ecs::read_column<Rocket>(world, archetype, chunk).size());
    });
    return summary;
}

std::vector<UnitView> units_of(const sim::SceneSimulation& simulation) {
    std::vector<UnitView> units;
    const ecs::World& world = simulation.world();
    const ecs::ComponentId rooftop_id = world.components().find<Rooftop>();
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto sites = ecs::read_column<UnitSite>(world, archetype, chunk);
        const auto kinds = ecs::read_column<UnitKind>(world, archetype, chunk);
        const auto weapons = ecs::read_column<Weapon>(world, archetype, chunk);
        const auto redeploys = ecs::read_column<Redeploy>(world, archetype, chunk);
        const auto healths = ecs::read_column<Health>(world, archetype, chunk);
        if (sites.empty() || kinds.size() != sites.size() || weapons.size() != sites.size() ||
            redeploys.size() != sites.size() || healths.size() != sites.size()) {
            return;
        }
        const bool rooftop = rooftop_id != ecs::invalid_type_id && archetype.mask().test(rooftop_id);
        for (std::size_t row = 0; row < sites.size(); ++row) {
            units.push_back(UnitView{sites[row].x, sites[row].y, kinds[row].id, rooftop, redeploys[row].ticks,
                                     redeploys[row].from_x, redeploys[row].from_y, weapons[row].cooldown,
                                     healths[row].points});
        }
    });
    return units;
}

std::vector<WallView> walls_of(const sim::SceneSimulation& simulation) {
    std::vector<WallView> walls;
    const ecs::World& world = simulation.world();
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto sites = ecs::read_column<WallSite>(world, archetype, chunk);
        const auto healths = ecs::read_column<Health>(world, archetype, chunk);
        if (sites.empty() || healths.size() != sites.size()) {
            return;
        }
        for (std::size_t row = 0; row < sites.size(); ++row) {
            walls.push_back(WallView{CellRect{sites[row].x, sites[row].y, sites[row].width, sites[row].height},
                                     healths[row].points, sites[row].kind});
        }
    });
    return walls;
}

namespace {

bool walkers_stand_on_cell(const ecs::World& world, std::uint32_t x, std::uint32_t y) {
    bool found = false;
    const float low_x = static_cast<float>(x) * cell_size;
    const float low_y = static_cast<float>(y) * cell_size;
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto positions = ecs::read_column<Position>(world, archetype, chunk);
        const auto kinds = ecs::read_column<WalkerKind>(world, archetype, chunk);
        if (positions.empty() || kinds.size() != positions.size()) {
            return;
        }
        for (const Position& position : positions) {
            found = found || (position.x >= low_x && position.x < low_x + cell_size && position.y >= low_y &&
                              position.y < low_y + cell_size);
        }
    });
    return found;
}

bool in_a_spawn_point(const sim::SceneSimulation& simulation, std::uint32_t x, std::uint32_t y) {
    for (const CellRect& area : spawn_points_of(simulation)) {
        if (rect_holds(area, x, y)) {
            return true;
        }
    }
    return false;
}

bool placing_phase(const Summary& summary) noexcept {
    return summary.phase == Phase::build || summary.phase == Phase::paused;
}

CommandResult preview_wall(const sim::SceneSimulation& simulation, const CellGrid& grid, const CityMap& city,
                           const Summary& summary, const PlayerCommand& command, std::uint32_t kind) {
    if (!placing_phase(summary)) {
        return CommandResult::wrong_phase;
    }
    if (summary.walls_used_by_kind[kind] >= summary.wall_budget_by_kind[kind]) {
        return CommandResult::no_budget;
    }
    const SiteKind site = unit_site_kind(grid, city, command.x, command.y);
    if (site != SiteKind::road) {
        return site == SiteKind::taken ? CommandResult::occupied : CommandResult::outside;
    }
    if (in_a_spawn_point(simulation, command.x, command.y)) {
        return CommandResult::occupied;
    }
    if (summary.phase == Phase::paused && walkers_stand_on_cell(simulation.world(), command.x, command.y)) {
        return CommandResult::walkers_there;
    }
    return CommandResult::accepted;
}

CommandResult preview_wall_removal(const sim::SceneSimulation& simulation, const Summary& summary,
                                   const PlayerCommand& command, CellRect& cells) {
    if (summary.phase != Phase::build) {
        return CommandResult::wrong_phase;
    }
    for (const WallView& wall : walls_of(simulation)) {
        if (command.x >= wall.cells.x && command.y >= wall.cells.y && command.x < wall.cells.x + wall.cells.width &&
            command.y < wall.cells.y + wall.cells.height) {
            cells = wall.cells;
            return CommandResult::accepted;
        }
    }
    return CommandResult::nothing_there;
}

CommandResult preview_unit(const sim::SceneSimulation& simulation, const CellGrid& grid, const CityMap& city,
                           const Summary& summary, const PlayerCommand& command, std::uint32_t kind) {
    if (!placing_phase(summary)) {
        return CommandResult::wrong_phase;
    }
    if (summary.units_used_by_kind[kind] >= summary.unit_budget_by_kind[kind]) {
        return CommandResult::no_budget;
    }
    const SiteKind site = unit_site_kind(grid, city, command.x, command.y);
    if (site != SiteKind::road && site != SiteKind::roof) {
        return site_failure(site);
    }
    if (in_a_spawn_point(simulation, command.x, command.y)) {
        return CommandResult::occupied;
    }
    if (site == SiteKind::road && summary.phase == Phase::paused &&
        walkers_stand_on_cell(simulation.world(), command.x, command.y)) {
        return CommandResult::walkers_there;
    }
    return CommandResult::accepted;
}

CommandResult preview_spawn(const sim::SceneSimulation& simulation, const CellGrid& grid, const CityMap& city,
                            const Summary& summary, const PlayerCommand& command, CellRect& cells) {
    if (summary.phase != Phase::build) {
        return CommandResult::wrong_phase;
    }
    if (summary.spawn_points >= spawn_point_limit) {
        return CommandResult::no_budget;
    }
    const SiteKind site = unit_site_kind(grid, city, command.x, command.y);
    if (site != SiteKind::road) {
        return site == SiteKind::taken ? CommandResult::occupied : CommandResult::outside;
    }
    if ((grid.cell(command.x, command.y) & flow_direction_mask) == 0) {
        return CommandResult::outside;
    }
    if (near_the_core(city, command.x, command.y)) {
        return CommandResult::too_close;
    }
    const CellRect yard = spawn_yard_around(city, command.x, command.y);
    cells = yard;
    if (!lies_in_the_field(city, yard)) {
        return CommandResult::outside;
    }
    if (!yard_can_be_cleared(grid, city, yard)) {
        return CommandResult::occupied;
    }
    for (const CellRect& other : spawn_points_of(simulation)) {
        if (rects_overlap(yard, other)) {
            return CommandResult::occupied;
        }
    }
    return CommandResult::accepted;
}

CommandResult preview_spawn_removal(const sim::SceneSimulation& simulation, const Summary& summary,
                                    const PlayerCommand& command, CellRect& cells) {
    if (summary.phase != Phase::build) {
        return CommandResult::wrong_phase;
    }
    for (const CellRect& area : spawn_points_of(simulation)) {
        if (rect_holds(area, command.x, command.y)) {
            cells = area;
            return CommandResult::accepted;
        }
    }
    return CommandResult::nothing_there;
}

CommandResult preview_unit_move(const sim::SceneSimulation& simulation, const CellGrid& grid, const CityMap& city,
                                const Summary& summary, const PlayerCommand& command) {
    if (summary.phase == Phase::defeat) {
        return CommandResult::wrong_phase;
    }
    if (!grid.contains(command.from_x, command.from_y)) {
        return CommandResult::outside;
    }
    const SiteKind destination = unit_site_kind(grid, city, command.x, command.y);
    if (destination != SiteKind::road && destination != SiteKind::roof) {
        return site_failure(destination);
    }
    if (in_a_spawn_point(simulation, command.x, command.y)) {
        return CommandResult::occupied;
    }
    for (const UnitView& unit : units_of(simulation)) {
        if (unit.x == command.from_x && unit.y == command.from_y) {
            return CommandResult::accepted;
        }
    }
    return CommandResult::nothing_there;
}

}

OrderPreview preview_order(const sim::SceneSimulation& simulation, const PlayerCommand& command) {
    OrderPreview preview;
    preview.cells = CellRect{command.x, command.y, 1, 1};
    const BlockScratch* scratch = scratch_of(simulation);
    const BlockRules* rules = simulation.world().resource<BlockRules>();
    if (scratch == nullptr || rules == nullptr) {
        return preview;
    }
    const Summary summary = summarize(simulation);
    const std::vector<std::uint8_t> cells = flow_cells_of(simulation);
    const CellGrid grid{cells, rules->columns, rules->rows};
    switch (command.kind) {
    case CommandKind::place_wood_wall:
        preview.result = preview_wall(simulation, grid, scratch->city, summary, command, wood_wall_kind);
        break;
    case CommandKind::place_brick_wall:
        preview.result = preview_wall(simulation, grid, scratch->city, summary, command, brick_wall_kind);
        break;
    case CommandKind::remove_wall:
        preview.result = preview_wall_removal(simulation, summary, command, preview.cells);
        break;
    case CommandKind::place_gunner:
        preview.result = preview_unit(simulation, grid, scratch->city, summary, command, gunner_kind);
        break;
    case CommandKind::place_rocketeer:
        preview.result = preview_unit(simulation, grid, scratch->city, summary, command, rocketeer_kind);
        break;
    case CommandKind::move_unit:
        preview.result = preview_unit_move(simulation, grid, scratch->city, summary, command);
        break;
    case CommandKind::place_spawn:
        preview.result = preview_spawn(simulation, grid, scratch->city, summary, command, preview.cells);
        break;
    case CommandKind::remove_spawn:
        preview.result = preview_spawn_removal(simulation, summary, command, preview.cells);
        break;
    case CommandKind::start_defence:
    case CommandKind::pause_defence:
    case CommandKind::new_game:
    case CommandKind::call_horde:
    case CommandKind::none:
    case CommandKind::count:
        break;
    }
    return preview;
}

std::span<const ScriptedCommand> scripted_plan_of(const sim::SceneSimulation& simulation) noexcept {
    const BlockScratch* scratch = scratch_of(simulation);
    return scratch == nullptr ? std::span<const ScriptedCommand>{} : std::span<const ScriptedCommand>(scratch->plan);
}

namespace {

const ScriptedCommand* scripted_order_at(const sim::SceneSimulation& simulation, std::uint64_t tick) noexcept {
    const CommandLedger* ledger = simulation.world().resource<CommandLedger>();
    if (ledger == nullptr || ledger->autoplay == 0) {
        return nullptr;
    }
    const std::span<const ScriptedCommand> plan = scripted_plan_of(simulation);
    const auto entry = std::lower_bound(plan.begin(), plan.end(), tick,
                                        [](const ScriptedCommand& command, std::uint64_t value) {
                                            return command.tick < value;
                                        });
    return entry == plan.end() || entry->tick != tick ? nullptr : &*entry;
}

}

bool scripted_order_is_due(const sim::SceneSimulation& simulation, std::uint64_t tick) noexcept {
    return scripted_order_at(simulation, tick) != nullptr;
}

void scripted_input(const sim::SceneSimulation& simulation, std::uint64_t tick,
                    std::vector<sim::ComponentEdit>& edits) {
    const ScriptedCommand* entry = scripted_order_at(simulation, tick);
    if (entry == nullptr) {
        return;
    }
    PlayerCommand command = entry->command;
    command.serial = (decode_command(control_bits(simulation)).serial + 1) % command_serial_modulus;
    edits.push_back(command_edit(encode_command(command)));
}

bool waits_for_input(const sim::SceneSimulation& simulation) {
    const RunState* run = simulation.world().resource<RunState>();
    const CommandLedger* ledger = simulation.world().resource<CommandLedger>();
    return run != nullptr && ledger != nullptr && ledger->autoplay == 0 && !defence_is_running(*run);
}

void describe(const sim::SceneSimulation& simulation, std::string& out) {
    constexpr std::array<std::string_view, 4> phase_names = {"build", "defence", "defeat", "paused"};
    const Summary summary = summarize(simulation);
    const SiegeTally* siege = simulation.world().resource<SiegeTally>();
    const BlastTally* blasts = simulation.world().resource<BlastTally>();
    char text[512];
    std::snprintf(text, sizeof(text),
                  "phase=%s defence_ticks=%llu core_health=%d walkers=%u peak_walkers=%u spawned=%llu kills=%llu "
                  "breaches=%llu units=%u walls=%u rockets=%u shots=%llu rockets_fired=%llu detonations=%llu "
                  "walls_lost=%u units_lost=%u flow_rebuilds=%u commands_accepted=%u commands_rejected=%u "
                  "structural_changes_last_tick=%u structural_changes_total=%llu pressing=%u peak_pressing=%u "
                  "going_around=%u",
                  phase_names[static_cast<std::size_t>(summary.phase)].data(),
                  static_cast<unsigned long long>(summary.defence_ticks), summary.core_health, summary.walkers,
                  summary.peak_walkers, static_cast<unsigned long long>(summary.spawned),
                  static_cast<unsigned long long>(summary.kills), static_cast<unsigned long long>(summary.breaches),
                  summary.units, summary.walls, summary.rockets, static_cast<unsigned long long>(summary.shots),
                  static_cast<unsigned long long>(summary.rockets_fired),
                  static_cast<unsigned long long>(blasts != nullptr ? blasts->detonations : 0),
                  siege != nullptr ? siege->walls_lost : 0U, siege != nullptr ? siege->units_lost : 0U,
                  summary.flow_rebuilds, summary.commands_accepted, summary.commands_rejected,
                  summary.structural_changes, static_cast<unsigned long long>(summary.structural_total),
                  summary.pressing, summary.peak_pressing, summary.going_around);
    out = text;
}

const CityMap* city_of(const sim::SceneSimulation& simulation) noexcept {
    const BlockScratch* scratch = scratch_of(simulation);
    return scratch == nullptr ? nullptr : &scratch->city;
}

std::vector<std::uint8_t> flow_cells_of(const sim::SceneSimulation& simulation) {
    const ecs::World& world = simulation.world();
    const BlockRules* rules = world.resource<BlockRules>();
    if (rules == nullptr) {
        return {};
    }
    std::vector<std::uint8_t> cells(static_cast<std::size_t>(rules->columns) * rules->rows, cell_solid);
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto tiles = ecs::read_column<FlowTile>(world, archetype, chunk);
        const auto indices = ecs::read_column<TileIndex>(world, archetype, chunk);
        if (tiles.empty() || indices.size() != tiles.size()) {
            return;
        }
        for (std::size_t row = 0; row < tiles.size(); ++row) {
            const std::uint32_t tile_x = indices[row].value % rules->tiles_x;
            const std::uint32_t tile_y = indices[row].value / rules->tiles_x;
            for (std::uint32_t local_y = 0; local_y < tile_side && tile_y * tile_side + local_y < rules->rows;
                 ++local_y) {
                const std::uint32_t first_x = tile_x * tile_side;
                const std::uint32_t run = std::min(tile_side, rules->columns - first_x);
                std::memcpy(cells.data() + static_cast<std::size_t>(tile_y * tile_side + local_y) * rules->columns +
                                first_x,
                            tiles[row].cells.data() + static_cast<std::size_t>(local_y) * tile_side, run);
            }
        }
    });
    return cells;
}

std::vector<CellRect> spawn_points_of(const sim::SceneSimulation& simulation) {
    std::vector<CellRect> areas;
    const ecs::World& world = simulation.world();
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        for (const GateSite& site : ecs::read_column<GateSite>(world, archetype, chunk)) {
            if (site.side == player_gate_side) {
                areas.push_back(CellRect{site.x, site.y, site.width, site.height});
            }
        }
    });
    return areas;
}

namespace {

std::uint32_t march_across_the_field(const CityMap& city, const FieldMarch& march, std::uint32_t start,
                                     std::vector<std::uint32_t>& road) {
    const std::uint32_t start_x = start % city.columns;
    const std::uint32_t start_y = start / city.columns;
    if (march.count == 0 || start_x >= march.wall_column) {
        return start;
    }
    const core::Vec2 from{(static_cast<float>(start_x) + 0.5F) * cell_size,
                          (static_cast<float>(start_y) + 0.5F) * cell_size};
    const core::Vec2 target = march_target(march, from, 0);
    const core::Vec2 to{target.x, (static_cast<float>(static_cast<std::uint32_t>(target.y / cell_size)) + 0.5F) *
                                      cell_size};
    const std::uint32_t steps = march.wall_column - start_x;
    for (std::uint32_t step = 0; step < steps; ++step) {
        const float along = static_cast<float>(step) / static_cast<float>(steps);
        const core::Vec2 point = from + (to - from) * along;
        const auto x = static_cast<std::uint32_t>(point.x / cell_size);
        const auto y = static_cast<std::uint32_t>(point.y / cell_size);
        road.push_back(static_cast<std::uint32_t>(city.index_of(x, y)));
    }
    return static_cast<std::uint32_t>(
        city.index_of(march.wall_column, static_cast<std::uint32_t>(to.y / cell_size)));
}

}

std::vector<std::vector<std::uint32_t>> gate_roads_of(const sim::SceneSimulation& simulation) {
    std::vector<std::vector<std::uint32_t>> roads;
    const CityMap* city = city_of(simulation);
    const std::vector<std::uint8_t> cells = flow_cells_of(simulation);
    if (city == nullptr || cells.size() != city->cells.size()) {
        return roads;
    }
    std::vector<std::uint32_t> starts;
    for (const CellRect& area : spawn_points_of(simulation)) {
        starts.push_back(static_cast<std::uint32_t>(city->index_of(area.x + area.width / 2, area.y + area.height / 2)));
    }
    if (starts.empty()) {
        for (const GateInfo& gate : city->gates) {
            starts.push_back(static_cast<std::uint32_t>(city->index_of(gate.cells.x, gate.cells.y)));
        }
    }
    const FieldMarch& march = scratch_of(simulation)->march;
    for (std::uint32_t cell : starts) {
        std::vector<std::uint32_t>& road = roads.emplace_back();
        cell = march_across_the_field(*city, march, cell, road);
        while (road.size() < cells.size()) {
            const std::uint32_t direction = cells[cell] & flow_direction_mask;
            road.push_back(cell);
            if ((cells[cell] & cell_core) != 0 || direction == 0) {
                break;
            }
            const auto x = static_cast<std::int64_t>(cell % city->columns) + flow_step_x[direction];
            const auto y = static_cast<std::int64_t>(cell / city->columns) + flow_step_y[direction];
            cell = static_cast<std::uint32_t>(y * city->columns + x);
        }
    }
    return roads;
}

sim::WorldExtent extent_of(const sim::SceneSimulation& simulation) {
    const BlockRules* rules = simulation.world().resource<BlockRules>();
    if (rules == nullptr) {
        const float side = static_cast<float>(parameters[0].default_value) * cell_size;
        return sim::WorldExtent{side, side};
    }
    return sim::WorldExtent{static_cast<float>(rules->columns) * cell_size,
                            static_cast<float>(rules->rows) * cell_size};
}

void setup_scene(sim::SceneSimulation& simulation) {
    ecs::World& world = simulation.world();
    const BlockParameters block_parameters = parameters_from_config(simulation.config());
    CityMap city = generate_city(simulation.config().seed, block_parameters.city);
    BlockRules rules;
    rules.columns = city.columns;
    rules.rows = city.rows;
    rules.tiles_x = (city.columns + tile_side - 1) / tile_side;
    rules.tiles_y = (city.rows + tile_side - 1) / tile_side;
    rules.gate_count = static_cast<std::uint32_t>(city.gates.size());
    rules.stress_walkers = block_parameters.stress_walkers;
    rules.costs.wall_penalty = block_parameters.wall_detour_cells * rules.costs.straight;
    rules.patience_units = block_parameters.patience_seconds * 60 / mood_period;
    rules.way_wall_penalty = way_around_wall_cells * rules.costs.straight;
    rules.city_fingerprint = city_fingerprint(city);
    rules.core_x = (static_cast<float>(city.core.x) + static_cast<float>(city.core.width) * 0.5F) * cell_size;
    rules.core_y = (static_cast<float>(city.core.y) + static_cast<float>(city.core.height) * 0.5F) * cell_size;
    register_types(simulation);
    const ecs::Entity control = world.create_with(BlockControl{});
    STRATA_ASSERT_MSG(control == control_entity(), "the last block control entity must receive the documented handle");
    Budget budget;
    budget.wall_budget = block_parameters.wall_budget;
    budget.unit_budget = block_parameters.unit_budget;
    CommandLedger ledger;
    ledger.autoplay = block_parameters.autoplay ? 1U : 0U;
    world.insert_resource(rules);
    world.insert_resource(RunState{});
    world.insert_resource(budget);
    world.insert_resource(ledger);
    world.insert_resource(CoreState{});
    world.insert_resource(HordeTally{});
    world.insert_resource(BattleTally{});
    world.insert_resource(GunTally{});
    world.insert_resource(BlastTally{});
    world.insert_resource(SiegeTally{});
    world.insert_resource(FlowState{});
    world.insert_resource(GridStamp{});
    const sim::SpatialGridConfig grid_config =
        sim::fit_grid_config(core::Vec2{0.0F, 0.0F}, core::Vec2{city.width(), city.height()}, horde_grid_cell);
    BlockScratch& scratch = simulation.emplace_scratch<BlockScratch>(std::move(city), grid_config);
    scratch.march = field_march_of(scratch.city);
    scratch.yards = yard_cells_of(scratch.city);
    scratch.field.load_static_flags(scratch.city);
    scratch.field.rebuild(rules.costs);
    scratch.plan = make_scripted_plan(scratch.city, scratch.field, block_parameters);
    create_tiles(world, rules, scratch.field);
    create_gates(world, scratch.city);
    add_command_system(simulation, scratch);
    add_gate_system(simulation, scratch);
    add_flow_system(simulation, scratch);
    add_grid_system(simulation, scratch);
    add_steer_system(simulation, scratch);
    add_aim_system(simulation, scratch);
    add_rocket_system(simulation, scratch);
    add_move_system(simulation, scratch);
    add_siege_system(simulation, scratch);
    add_referee_system(simulation);
}

void collect_draw_list(const sim::SceneSimulation& simulation, sim::DrawList& out) {
    draw_block_scene(simulation, nullptr, out);
}

void collect_view_draw_list(const sim::SceneSimulation& simulation, const sim::DrawView& view, sim::DrawList& out) {
    draw_block_scene(simulation, &view, out);
}

}
