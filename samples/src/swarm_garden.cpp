#include "strata/samples/swarm_garden.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <span>
#include <vector>

#include "garden_components.h"
#include "garden_kernels.h"
#include "garden_look.h"
#include "strata/core/assertion.h"
#include "strata/core/integer_mix.h"
#include "strata/core/math_functions.h"
#include "strata/core/pcg32.h"
#include "strata/jobs/parallel_for.h"
#include "strata/ecs/query.h"
#include "strata/ecs/read_view.h"
#include "strata/ecs/system_params.h"
#include "strata/sim/flock_kernels.h"
#include "strata/sim/workload_components.h"

namespace strata::samples::garden {
namespace {

using sim::workloads::GridStamp;
using sim::workloads::LogicalId;
using sim::workloads::Position;
using sim::workloads::Velocity;
namespace flock = sim::workloads::flock;
using ecs::Query;
using ecs::Read;
using ecs::Res;
using ecs::ResMut;
using ecs::SystemContext;
using ecs::Write;

using GridQuery = Query<Read<Position>, Read<Velocity>, Read<Species>>;
using SteerQuery = Query<Write<Velocity>, Write<Vigor>, Read<LogicalId>, Read<Species>>;
using ControlQuery = Query<Read<GardenControl>>;
using IntegrateQuery = Query<Write<Position>, Read<Velocity>>;

constexpr std::size_t slot_fill_grain = 2048;
constexpr std::uint32_t pointer_axis_maximum = 65535;
constexpr std::uint64_t attract_flag = 1ULL << 32U;
constexpr std::uint64_t repel_flag = 1ULL << 33U;

struct GardenScratch final : sim::SceneScratch {
    explicit GardenScratch(const flock::Settings& settings) : frame(settings) {}

    GardenFrame frame;
};

GardenSettings settings_from(const sim::SceneConfig& config) {
    const flock::Settings base = flock::make_settings(config.entity_count);
    GardenSettings settings;
    settings.width = base.width;
    settings.height = base.height;
    settings.radius = base.radius;
    settings.pointer_reach = std::max(0.14F * settings.width, 80.0F);
    settings.pointer_core = std::max(0.01F * settings.width, 20.0F);
    const auto value_at = [&config](std::size_t index) {
        return index < config.parameters.size() ? config.parameters[index] : parameters[index].default_value;
    };
    settings.scripted_pointer = value_at(0) != 0.0 ? 1U : 0U;
    settings.pointer_strength = static_cast<float>(value_at(1));
    settings.wander = static_cast<float>(value_at(2));
    return settings;
}

void register_types(sim::SceneSimulation& simulation) {
    ecs::World& world = simulation.world();
    const ecs::ComponentId control_id = world.register_component<GardenControl>();
    STRATA_ASSERT_MSG(control_id == 0, "the garden control component must be the first registered component");
    world.register_component<Position>();
    world.register_component<Velocity>();
    world.register_component<LogicalId>();
    world.register_component<Species>();
    world.register_component<Vigor>();
    simulation.reflect<GardenControl>("Control", {STRATA_FIELD(GardenControl, bits)});
    simulation.reflect<Position>("Position", {STRATA_FIELD(Position, x), STRATA_FIELD(Position, y)});
    simulation.reflect<Velocity>("Velocity", {STRATA_FIELD(Velocity, x), STRATA_FIELD(Velocity, y)});
    simulation.reflect<LogicalId>("LogicalId", {STRATA_FIELD(LogicalId, value)});
    simulation.reflect<Species>("Species", {STRATA_FIELD(Species, id)});
    simulation.reflect<Vigor>("Vigor", {STRATA_FIELD(Vigor, ticks)});
}

void spawn_agents(ecs::World& world, std::uint64_t seed, std::uint32_t count) {
    const ecs::Entity control = world.create_with(GardenControl{});
    STRATA_ASSERT_MSG(control == control_entity(), "the garden control entity must receive the documented handle");
    const flock::Settings base = flock::make_settings(count);
    for (std::uint32_t id = 0; id < count; ++id) {
        const flock::Spawn spawn = flock::make_boid(seed, id, base);
        world.create_with(spawn.position, spawn.velocity, spawn.id, Species{species_of(id)}, Vigor{});
    }
}

std::uint32_t size_chunk_bases(GardenFrame& frame, const ecs::World& world,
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

void add_grid_system(sim::SceneSimulation& simulation, GardenFrame& frame) {
    GardenFrame* state = &frame;
    simulation.scheduler().add_system<GridQuery, ResMut<GridStamp>>(
        simulation.world(), "garden_grid", [state](SystemContext& context, auto& query, auto& stamp) {
            const std::vector<ecs::QueryChunk> chunks = query.chunks(context.world());
            const std::uint32_t total = size_chunk_bases(*state, context.world(), chunks);
            state->snapshot.resize(total);
            state->species.resize(total);
            query.for_each_chunk_parallel(context, [state](const auto& view) {
                const std::uint32_t base = state->chunk_base[view.archetype_index()][view.chunk_index()];
                const auto positions = view.template read<Position>();
                const auto velocities = view.template read<Velocity>();
                const auto species = view.template read<Species>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    state->snapshot.set(base + row, positions[row], velocities[row]);
                    state->species[base + row] = static_cast<std::uint8_t>(species[row].id);
                }
            });
            state->snapshot.finish_parallel(context.task_context(), context.job_label());
            const std::span<const std::uint32_t> sorted = state->snapshot.grid().sorted_items();
            state->slots.resize(total);
            jobs::parallel_for(
                context.task_context(), jobs::IndexRange{0, total}, slot_fill_grain,
                [state, sorted](jobs::IndexRange leaf, std::uint32_t) {
                    for (std::size_t slot = leaf.begin; slot < leaf.end; ++slot) {
                        const std::uint32_t item = sorted[slot];
                        state->slots[slot] = Slot{state->snapshot.position(item), state->snapshot.velocity(item),
                                                  state->species[item], item};
                    }
                },
                context.job_label());
            stamp->tick = context.tick();
        });
}

void add_steer_system(sim::SceneSimulation& simulation, GardenFrame& frame) {
    GardenFrame* state = &frame;
    simulation.scheduler().add_system<SteerQuery, ControlQuery, Res<GridStamp>, Res<GardenSettings>,
                                      ResMut<GardenTally>>(
        simulation.world(), "garden_steer",
        [state](SystemContext& context, auto& agents, auto& controls, auto&, auto& settings_param, auto& tally) {
            std::uint64_t control_bits = 0;
            controls.for_each_chunk(context, [&control_bits](const auto& view) {
                const auto control = view.template read<GardenControl>();
                if (view.size() > 0) {
                    control_bits = control[0].bits;
                }
            });
            const GardenSettings settings = *settings_param;
            const std::uint64_t seed = context.world().seed();
            const std::uint64_t tick = context.tick();
            const PointerSet pointers = resolve_pointers(settings, control_bits, tick);
            const GardenFrame& frame_view = *state;
            const CatchCount fed = agents.reduce_chunks(
                context, CatchCount{},
                [&](const auto& view) {
                    const std::uint32_t base = frame_view.chunk_base[view.archetype_index()][view.chunk_index()];
                    const auto velocities = view.template write<Velocity>();
                    const auto vigors = view.template write<Vigor>();
                    const auto ids = view.template read<LogicalId>();
                    const auto species = view.template read<Species>();
                    CatchCount partial;
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        const AgentOutcome outcome = steer_agent(frame_view, settings, pointers, base + row,
                                                                 ids[row].value, species[row].id, vigors[row].ticks,
                                                                 seed, tick);
                        velocities[row] = Velocity{outcome.velocity.x, outcome.velocity.y};
                        vigors[row].ticks = outcome.vigor;
                        partial.value += outcome.fed ? 1U : 0U;
                    }
                    return partial;
                },
                [](CatchCount left, const CatchCount& right) {
                    left.value += right.value;
                    return left;
                });
            tally->catches += fed.value;
        });
}

void add_integrate_system(sim::SceneSimulation& simulation) {
    simulation.scheduler().add_system<IntegrateQuery, Res<GardenSettings>>(
        simulation.world(), "garden_integrate", [](SystemContext& context, auto& query, auto& settings_param) {
            const GardenSettings settings = *settings_param;
            query.for_each_chunk_parallel(context, [&settings](const auto& view) {
                const auto positions = view.template write<Position>();
                const auto velocities = view.template read<Velocity>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    flock::integrate(positions[row], velocities[row]);
                    positions[row].x = std::clamp(positions[row].x, 0.0F, settings.width);
                    positions[row].y = std::clamp(positions[row].y, 0.0F, settings.height);
                }
            });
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

struct AgentColumns {
    std::span<const Position> positions;
    std::span<const Velocity> velocities;
    std::span<const Species> species;
    std::span<const Vigor> vigors;
    std::span<const ecs::Entity> entities;
};

template <typename Visit>
void for_each_agent_chunk(const ecs::World& world, Visit&& visit) {
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        AgentColumns columns{ecs::read_column<Position>(world, archetype, chunk),
                             ecs::read_column<Velocity>(world, archetype, chunk),
                             ecs::read_column<Species>(world, archetype, chunk),
                             ecs::read_column<Vigor>(world, archetype, chunk), archetype.entities(chunk)};
        const std::size_t rows = columns.positions.size();
        if (rows == 0 || columns.velocities.size() != rows || columns.species.size() != rows ||
            columns.vigors.size() != rows) {
            return;
        }
        visit(columns);
    });
}

struct ViewBounds {
    float min_x = 0.0F;
    float min_y = 0.0F;
    float max_x = 0.0F;
    float max_y = 0.0F;
    float pixels_per_unit = 1.0F;
    float detail = 1.0F;

    bool contains(core::Vec2 point, float margin) const noexcept {
        return point.x >= min_x - margin && point.x <= max_x + margin && point.y >= min_y - margin &&
               point.y <= max_y + margin;
    }
};

float detail_at(float pixels_per_unit) noexcept {
    const float t = std::clamp((pixels_per_unit - look::far_pixels_per_unit) /
                                   (look::near_pixels_per_unit - look::far_pixels_per_unit),
                               0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
}

ViewBounds bounds_for(const GardenSettings& settings, const sim::DrawView* view) noexcept {
    if (view == nullptr) {
        return ViewBounds{0.0F, 0.0F, settings.width, settings.height, 1.0F, 1.0F};
    }
    return ViewBounds{std::max(view->min_x, 0.0F), std::max(view->min_y, 0.0F), std::min(view->max_x, settings.width),
                      std::min(view->max_y, settings.height), view->pixels_per_unit,
                      detail_at(view->pixels_per_unit)};
}

float edge_fade(const GardenSettings& settings, const Position& position) noexcept {
    const float inside = std::min(std::min(position.x, settings.width - position.x),
                                  std::min(position.y, settings.height - position.y));
    return std::clamp(inside / look::edge_fade_distance, look::edge_fade_floor, 1.0F);
}

float unit_noise(core::Pcg32& random) noexcept {
    return static_cast<float>(random.next_u32() >> 8U) / static_cast<float>(1U << 24U);
}

std::uint64_t ground_revision(const GardenSettings& settings, std::uint64_t seed) noexcept {
    std::uint32_t width_bits = 0;
    std::memcpy(&width_bits, &settings.width, sizeof(width_bits));
    return core::combine64(core::combine64(seed, width_bits), look::ground_revision_salt) | 1ULL;
}

void add_ground(const GardenSettings& settings, std::uint64_t seed, bool near, sim::DrawList& out) {
    const float half_width = settings.width * 0.5F;
    const float half_height = settings.height * 0.5F;
    sim::DrawItem plate = sim::decoration(half_width, half_height, half_width, look::ground_plate,
                                          sim::ShapeKind::rectangle);
    out.items.push_back(sim::with_heading(plate, 1.0F, 0.0F, half_height / half_width));
    core::Pcg32 random(seed, look::ground_stream);
    for (std::uint32_t bed = 0; bed < look::moss_bed_count; ++bed) {
        const float x = settings.width * (0.04F + 0.92F * unit_noise(random));
        const float y = settings.height * (0.04F + 0.92F * unit_noise(random));
        const float radius = settings.width * (0.07F + 0.13F * unit_noise(random));
        out.items.push_back(sim::decoration(x, y, radius, look::moss_bed, sim::ShapeKind::glow));
    }
    if (near) {
        const float spacing = settings.width / static_cast<float>(look::lattice_per_side);
        const float dot = spacing * look::lattice_dot_fraction;
        for (std::uint32_t row = 0; row < look::lattice_per_side; ++row) {
            for (std::uint32_t column = 0; column < look::lattice_per_side; ++column) {
                const float x = (static_cast<float>(column) + 0.5F) * spacing;
                const float y = (static_cast<float>(row) + 0.5F) * spacing;
                out.items.push_back(sim::decoration(x, y, dot, look::lattice_dot, sim::ShapeKind::circle));
            }
        }
    }
    out.static_count = out.items.size();
    out.static_revision = ground_revision(settings, seed) + (near ? 2U : 0U);
}

float density_bin_size(float pixels_per_unit) noexcept {
    const float wanted = look::density_bin_pixels / std::max(pixels_per_unit, 1.0e-3F);
    float size = 1.0F;
    while (size < wanted) {
        size *= 2.0F;
    }
    return size;
}

struct DensityBin {
    std::array<std::uint32_t, predator_species> prey{};
    std::uint32_t startled = 0;
};

sim::Color8 bin_color(const DensityBin& bin, float expected, float strength) noexcept {
    const std::uint32_t total = bin.prey[0] + bin.prey[1] + bin.prey[2];
    float r = 0.0F;
    float g = 0.0F;
    float b = 0.0F;
    float weights = 0.0F;
    for (std::uint32_t species = 0; species < predator_species; ++species) {
        const float count = static_cast<float>(bin.prey[species]);
        weights += count * count;
    }
    for (std::uint32_t species = 0; species < predator_species; ++species) {
        const float count = static_cast<float>(bin.prey[species]);
        const float weight = count * count / weights;
        r += weight * static_cast<float>(species_colors[species].r);
        g += weight * static_cast<float>(species_colors[species].g);
        b += weight * static_cast<float>(species_colors[species].b);
    }
    const sim::Color8 blended{static_cast<std::uint8_t>(r + 0.5F), static_cast<std::uint8_t>(g + 0.5F),
                              static_cast<std::uint8_t>(b + 0.5F), 255};
    const float startled = static_cast<float>(bin.startled) / static_cast<float>(total);
    const sim::Color8 tinted = look::mix(blended, look::startle_flash, startled * look::startle_whitening);
    const float density = static_cast<float>(total) / expected;
    const float response = density / (density + look::density_saturation);
    const float intensity = response * response;
    return look::with_alpha(tinted, look::density_peak_alpha * intensity * strength);
}

void add_density_field(const ecs::World& world, const GardenSettings& settings, const ViewBounds& bounds,
                       sim::DrawList& out) {
    const float size = density_bin_size(bounds.pixels_per_unit);
    const auto first_column = static_cast<std::int64_t>(core::math::floor(bounds.min_x / size)) - 1;
    const auto first_row = static_cast<std::int64_t>(core::math::floor(bounds.min_y / size)) - 1;
    const auto last_column = static_cast<std::int64_t>(core::math::floor(bounds.max_x / size)) + 1;
    const auto last_row = static_cast<std::int64_t>(core::math::floor(bounds.max_y / size)) + 1;
    if (last_column < first_column || last_row < first_row) {
        return;
    }
    const auto columns = static_cast<std::size_t>(last_column - first_column + 1);
    const auto rows = static_cast<std::size_t>(last_row - first_row + 1);
    std::vector<DensityBin> bins(columns * rows);
    const float origin_x = static_cast<float>(first_column) * size;
    const float origin_y = static_cast<float>(first_row) * size;
    const float inverse = 1.0F / size;
    for_each_agent_chunk(world, [&](const AgentColumns& agents) {
        for (std::size_t row = 0; row < agents.positions.size(); ++row) {
            const std::uint32_t species = agents.species[row].id;
            if (species >= predator_species) {
                continue;
            }
            const float column_f = (agents.positions[row].x - origin_x) * inverse;
            const float row_f = (agents.positions[row].y - origin_y) * inverse;
            if (column_f < 0.0F || row_f < 0.0F) {
                continue;
            }
            const auto column = static_cast<std::size_t>(column_f);
            const auto line = static_cast<std::size_t>(row_f);
            if (column >= columns || line >= rows) {
                continue;
            }
            DensityBin& bin = bins[line * columns + column];
            ++bin.prey[species];
            bin.startled += agents.vigors[row].ticks > 0 ? 1U : 0U;
        }
    });
    const float area_per_agent = settings.width * settings.height / static_cast<float>(std::max<std::size_t>(world.entity_count(), 1));
    const float expected = std::max(size * size / area_per_agent, 1.0F);
    const float half = size * look::density_bin_overlap;
    for (std::size_t line = 0; line < rows; ++line) {
        for (std::size_t column = 0; column < columns; ++column) {
            const DensityBin& bin = bins[line * columns + column];
            if (bin.prey[0] + bin.prey[1] + bin.prey[2] == 0) {
                continue;
            }
            const Position center{origin_x + (static_cast<float>(column) + 0.5F) * size,
                                  origin_y + (static_cast<float>(line) + 0.5F) * size};
            const float strength = (1.0F - bounds.detail) * edge_fade(settings, center);
            out.items.push_back(sim::decoration(center.x, center.y, half, bin_color(bin, expected, strength),
                                                sim::ShapeKind::glow, sim::DrawLayer::glow));
        }
    }
}

core::Vec2 heading_of(const Velocity& velocity) noexcept {
    const float length_squared = velocity.x * velocity.x + velocity.y * velocity.y;
    if (!(length_squared > 1.0e-6F)) {
        return core::Vec2{1.0F, 0.0F};
    }
    const float inverse = 1.0F / core::math::sqrt(length_squared);
    return core::Vec2{velocity.x * inverse, velocity.y * inverse};
}

sim::DrawItem shaped_agent(const Position& position, const Velocity& velocity, std::uint32_t species, float half_length,
                           sim::Color8 color, ecs::Entity entity) noexcept {
    const look::SpeciesLook& shape = look::species_looks[species];
    const core::Vec2 heading = heading_of(velocity);
    const sim::DrawItem item{position.x, position.y, half_length, color, shape.shape, entity};
    return sim::with_heading(item, heading.x, heading.y, shape.width_ratio);
}

sim::DrawItem fleck(const Position& position, float half, sim::Color8 color, ecs::Entity entity) noexcept {
    sim::DrawItem item = sim::decoration(position.x, position.y, half, color, sim::ShapeKind::glow, sim::DrawLayer::glow);
    item.entity = entity;
    return item;
}

std::uint32_t fleck_keep_threshold(float crowding) noexcept {
    const float share = std::clamp(crowding * crowding / look::fleck_full_share_crowding, look::fleck_minimum_share, 1.0F);
    return static_cast<std::uint32_t>(share * static_cast<float>(look::fleck_share_steps));
}

bool keeps_fleck(ecs::Entity entity, std::uint32_t threshold) noexcept {
    return (core::mix64(entity.index) % look::fleck_share_steps) < threshold;
}

void add_prey(const ecs::World& world, const GardenSettings& settings, const ViewBounds& bounds, sim::DrawList& out) {
    const float margin = look::prey_half_length * 2.0F + look::fleck_pixels / bounds.pixels_per_unit;
    const float far = 1.0F - bounds.detail;
    const float fleck_half = look::fleck_pixels / bounds.pixels_per_unit;
    const float crowding = bounds.pixels_per_unit / look::fleck_reference_pixels_per_unit;
    const std::uint32_t keep = fleck_keep_threshold(crowding);
    const float share = static_cast<float>(keep) / static_cast<float>(look::fleck_share_steps);
    const float fleck_alpha = look::fleck_alpha / share *
                              std::clamp(crowding * core::math::sqrt(crowding), look::fleck_minimum_scale,
                                         look::fleck_maximum_scale);
    const float shape_alpha = 255.0F * bounds.detail;
    const float startle_scale = 1.0F / static_cast<float>(std::max(settings.startle_ticks, 1U));
    const float inner_left = look::edge_fade_distance;
    const float inner_right = settings.width - look::edge_fade_distance;
    const float inner_top = look::edge_fade_distance;
    const float inner_bottom = settings.height - look::edge_fade_distance;
    std::array<sim::Color8, predator_species> calm_flecks{};
    for (std::uint32_t species = 0; species < predator_species; ++species) {
        calm_flecks[species] = look::with_alpha(species_colors[species], fleck_alpha * far);
    }
    for_each_agent_chunk(world, [&](const AgentColumns& agents) {
        for (std::size_t row = 0; row < agents.positions.size(); ++row) {
            const std::uint32_t species = agents.species[row].id;
            const Position& position = agents.positions[row];
            if (species >= predator_species || !bounds.contains(core::Vec2{position.x, position.y}, margin)) {
                continue;
            }
            const std::uint32_t vigor = agents.vigors[row].ticks;
            const ecs::Entity entity = agents.entities[row];
            const bool interior = position.x > inner_left && position.x < inner_right && position.y > inner_top &&
                                  position.y < inner_bottom;
            if (far > 0.0F && keeps_fleck(entity, keep)) {
                if (vigor == 0 && interior) {
                    out.items.push_back(fleck(position, fleck_half, calm_flecks[species], entity));
                } else {
                    const float charge = static_cast<float>(vigor) * startle_scale;
                    const sim::Color8 color = look::mix(species_colors[species], look::startle_flash, 0.6F * charge);
                    const float alpha = fleck_alpha * far * edge_fade(settings, position) * (1.0F + 0.6F * charge);
                    out.items.push_back(fleck(position, fleck_half, look::with_alpha(color, alpha), entity));
                }
            }
            if (bounds.detail > 0.0F) {
                const float charge = static_cast<float>(vigor) * startle_scale;
                const sim::Color8 color = look::mix(species_colors[species], look::startle_flash, 0.6F * charge);
                out.items.push_back(shaped_agent(position, agents.velocities[row], species,
                                                 look::prey_half_length * (1.0F + look::startle_growth * charge),
                                                 look::with_alpha(color, shape_alpha), entity));
            }
        }
    });
}

void add_catch_ring(const Position& position, std::uint32_t age, const ViewBounds& bounds, float shown,
                    ecs::Entity hunter, sim::DrawList& out) {
    const float progress = static_cast<float>(age) / static_cast<float>(look::catch_ring_ticks);
    const float radius = look::catch_ring_start + (look::catch_ring_end - look::catch_ring_start) * progress;
    const float band = look::catch_ring_band_pixels / bounds.pixels_per_unit;
    const float fade = 1.0F - progress;
    sim::DrawItem ring = sim::ring_item(position.x, position.y, radius, band,
                                        look::with_alpha(look::catch_ring, 230.0F * fade * fade * shown));
    ring.entity = hunter;
    out.items.push_back(ring);
}

void add_predators(const ecs::World& world, const GardenSettings& settings, const ViewBounds& bounds,
                   sim::DrawList& out) {
    const float margin = look::catch_ring_end;
    const sim::Color8 hot = species_colors[predator_species];
    for_each_agent_chunk(world, [&](const AgentColumns& agents) {
        for (std::size_t row = 0; row < agents.positions.size(); ++row) {
            const Position& position = agents.positions[row];
            if (agents.species[row].id != predator_species ||
                !bounds.contains(core::Vec2{position.x, position.y}, margin)) {
                continue;
            }
            const std::uint32_t vigor = agents.vigors[row].ticks;
            const std::uint32_t rest = std::max(settings.rest_ticks, 1U);
            const bool resting = vigor > 0;
            const std::uint32_t age = resting ? rest - std::min(vigor, rest) : look::catch_ring_ticks;
            const float calm = static_cast<float>(vigor) / static_cast<float>(rest);
            const sim::Color8 body = resting ? look::mix(hot, look::resting_hunter, 0.35F + 0.65F * calm) : hot;
            const float far = 1.0F - bounds.detail;
            if (far > 0.0F) {
                const float unit = 1.0F / bounds.pixels_per_unit;
                const bool feeding = age < look::far_catch_ticks;
                const float flare = feeding ? 1.0F - static_cast<float>(age) / static_cast<float>(look::far_catch_ticks) : 0.0F;
                const float alpha = resting && !feeding ? look::far_resting_alpha : look::far_hunter_alpha + 160.0F * flare;
                out.items.push_back(fleck(position, look::far_hunter_glow_pixels * unit * (1.0F + flare),
                                          look::with_alpha(resting && !feeding ? body : hot, alpha * far),
                                          agents.entities[row]));
            }
            if (bounds.detail > 0.0F) {
                const float shown = bounds.detail;
                if (!resting) {
                    sim::DrawItem glow = sim::decoration(position.x, position.y, look::hunter_glow_radius,
                                                         look::with_alpha(look::hunter_glow, look::hunter_glow.a * shown),
                                                         sim::ShapeKind::glow, sim::DrawLayer::glow);
                    glow.entity = agents.entities[row];
                    out.items.push_back(glow);
                }
                if (age < look::catch_ring_ticks) {
                    add_catch_ring(position, age, bounds, shown, agents.entities[row], out);
                }
                out.items.push_back(shaped_agent(position, agents.velocities[row], predator_species,
                                                 look::predator_half_length, look::with_alpha(body, 255.0F * shown),
                                                 agents.entities[row]));
            }
        }
    });
}

void add_pointer_marks(const sim::SceneSimulation& simulation, const GardenSettings& settings,
                       const ViewBounds& bounds, sim::DrawList& out) {
    const ecs::World& world = simulation.world();
    const std::uint64_t tick = world.tick() > 0 ? world.tick() - 1 : 0;
    const PointerSet pointers = resolve_pointers(settings, pointer_bits(simulation), tick);
    const float unit = 1.0F / bounds.pixels_per_unit;
    for (std::uint32_t index = 0; index < pointers.count; ++index) {
        const PointerSource& source = pointers.items[index];
        const bool attract = source.direction > 0.0F;
        const sim::Color8 tint = attract ? look::attract_mark : look::repel_mark;
        const float x = source.position.x;
        const float y = source.position.y;
        out.items.push_back(sim::decoration(x, y, settings.pointer_reach, look::with_alpha(tint, 9.0F),
                                            sim::ShapeKind::circle, sim::DrawLayer::ground));
        out.items.push_back(sim::ring_item(x, y, settings.pointer_reach, look::pointer_band_pixels * unit,
                                           look::with_alpha(tint, 170.0F)));
        out.items.push_back(sim::ring_item(x, y, settings.pointer_core, look::pointer_band_pixels * unit,
                                           look::with_alpha(tint, 110.0F)));
        const float mark = look::pointer_mark_pixels * unit;
        if (attract) {
            out.items.push_back(sim::decoration(x, y, mark * 0.6F, look::with_alpha(tint, 235.0F),
                                                sim::ShapeKind::circle, sim::DrawLayer::top));
        } else {
            out.items.push_back(sim::bar_item(x - mark * 0.7071F, y - mark * 0.7071F, 0.7071F, 0.7071F, mark * 2.0F,
                                              look::pointer_band_pixels * 1.4F * unit, look::with_alpha(tint, 235.0F)));
            out.items.push_back(sim::bar_item(x - mark * 0.7071F, y + mark * 0.7071F, 0.7071F, -0.7071F, mark * 2.0F,
                                              look::pointer_band_pixels * 1.4F * unit, look::with_alpha(tint, 235.0F)));
        }
    }
}

void collect_garden(const sim::SceneSimulation& simulation, const sim::DrawView* view, sim::DrawList& out) {
    const ecs::World& world = simulation.world();
    const GardenSettings* settings = world.resource<GardenSettings>();
    if (settings == nullptr) {
        return;
    }
    const ViewBounds bounds = bounds_for(*settings, view);
    add_ground(*settings, simulation.config().seed, bounds.detail >= 0.5F, out);
    if (bounds.detail < 1.0F) {
        add_density_field(world, *settings, bounds, out);
    }
    out.fixed_count = out.items.size();
    add_pointer_marks(simulation, *settings, bounds, out);
    add_prey(world, *settings, bounds, out);
    add_predators(world, *settings, bounds, out);
}
}

std::uint64_t encode_pointer(const PointerCommand& command, const sim::WorldExtent& extent) noexcept {
    if (!command.attract && !command.repel) {
        return 0;
    }
    const float unit_x = std::clamp(command.x / extent.width, 0.0F, 1.0F);
    const float unit_y = std::clamp(command.y / extent.height, 0.0F, 1.0F);
    const auto quantised_x = static_cast<std::uint64_t>(unit_x * static_cast<float>(pointer_axis_maximum) + 0.5F);
    const auto quantised_y = static_cast<std::uint64_t>(unit_y * static_cast<float>(pointer_axis_maximum) + 0.5F);
    return quantised_x | (quantised_y << 16U) | (command.attract ? attract_flag : 0ULL) |
           (command.repel ? repel_flag : 0ULL);
}

PointerCommand decode_pointer(std::uint64_t bits, const sim::WorldExtent& extent) noexcept {
    PointerCommand command;
    command.attract = (bits & attract_flag) != 0U;
    command.repel = (bits & repel_flag) != 0U;
    command.x = static_cast<float>(bits & 0xffffU) / static_cast<float>(pointer_axis_maximum) * extent.width;
    command.y = static_cast<float>((bits >> 16U) & 0xffffU) / static_cast<float>(pointer_axis_maximum) * extent.height;
    return command;
}

sim::ComponentEdit pointer_edit(std::uint64_t bits) noexcept {
    sim::ComponentEdit edit;
    edit.entity = control_entity();
    edit.component = 0;
    edit.offset = static_cast<std::uint32_t>(offsetof(GardenControl, bits));
    edit.type = ecs::FieldType::u64;
    edit.bits = bits;
    return edit;
}

std::uint64_t pointer_bits(const sim::SceneSimulation& simulation) noexcept {
    const ecs::World& world = simulation.world();
    if (!world.alive(control_entity()) || !world.has_id(control_entity(), 0)) {
        return 0;
    }
    GardenControl control;
    std::memcpy(&control, world.get_bytes(control_entity(), 0), sizeof(control));
    return control.bits;
}

sim::WorldExtent extent_of(const sim::SceneSimulation& simulation) {
    const GardenSettings* settings = simulation.world().resource<GardenSettings>();
    if (settings == nullptr) {
        const float side = flock::make_settings(default_agent_count).width;
        return sim::WorldExtent{side, side};
    }
    return sim::WorldExtent{settings->width, settings->height};
}

Summary summarize(const sim::SceneSimulation& simulation) {
    Summary summary;
    const ecs::World& world = simulation.world();
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto species = ecs::read_column<Species>(world, archetype, chunk);
        const auto vigors = ecs::read_column<Vigor>(world, archetype, chunk);
        if (species.empty() || vigors.size() != species.size()) {
            return;
        }
        for (std::size_t row = 0; row < species.size(); ++row) {
            const std::uint32_t id = std::min(species[row].id, species_count - 1);
            ++summary.species[id];
            ++summary.agents;
            if (vigors[row].ticks > 0) {
                if (id == predator_species) {
                    ++summary.resting;
                } else {
                    ++summary.startled;
                }
            }
        }
    });
    if (const GardenTally* tally = world.resource<GardenTally>(); tally != nullptr) {
        summary.catches = tally->catches;
    }
    return summary;
}

std::uint32_t peak_cell_population(const sim::SceneSimulation& simulation) noexcept {
    const auto* scratch = static_cast<const GardenScratch*>(simulation.scratch());
    if (scratch == nullptr || scratch->frame.snapshot.size() == 0) {
        return 0;
    }
    const sim::SpatialGrid& grid = scratch->frame.snapshot.grid();
    std::uint32_t peak = 0;
    for (std::uint32_t cell = 0; cell < grid.cell_count(); ++cell) {
        peak = std::max(peak, static_cast<std::uint32_t>(grid.cell_items(cell).size()));
    }
    return peak;
}

void setup_scene(sim::SceneSimulation& simulation) {
    ecs::World& world = simulation.world();
    const GardenSettings settings = settings_from(simulation.config());
    register_types(simulation);
    world.insert_resource(settings);
    world.insert_resource(GridStamp{});
    world.insert_resource(GardenTally{});
    spawn_agents(world, simulation.config().seed, simulation.config().entity_count);
    GardenScratch& scratch = simulation.emplace_scratch<GardenScratch>(flock::make_settings(simulation.config().entity_count));
    add_grid_system(simulation, scratch.frame);
    add_steer_system(simulation, scratch.frame);
    add_integrate_system(simulation);
}

void collect_draw_list(const sim::SceneSimulation& simulation, sim::DrawList& out) {
    collect_garden(simulation, nullptr, out);
}

void collect_view_draw_list(const sim::SceneSimulation& simulation, const sim::DrawView& view, sim::DrawList& out) {
    collect_garden(simulation, &view, out);
}

}
