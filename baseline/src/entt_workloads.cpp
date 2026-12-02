#include "strata/baseline/entt_workloads.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

#include <entt/entt.hpp>

#include "strata/core/merge_order.h"

#include "strata/sim/churn_kernels.h"
#include "strata/sim/flock_kernels.h"
#include "strata/sim/particle_kernels.h"
#include "strata/sim/physics_frame.h"
#include "strata/sim/physics_kernels.h"
#include "strata/sim/physics_layouts.h"
#include "strata/sim/workload_components.h"

namespace strata::baseline {
namespace {

using namespace sim::workloads;

template <typename Component>
void add_pool_stats(sim::StorageStats& stats, const entt::registry& registry) {
    const auto* pool = registry.storage<Component>();
    if (pool == nullptr) {
        return;
    }
    constexpr std::size_t element_bytes =
        (std::is_empty_v<Component> || std::is_same_v<Component, entt::entity>) ? 0 : sizeof(Component);
    stats.payload_bytes += pool->size() * (element_bytes + sizeof(entt::entity));
    stats.reserved_bytes += pool->capacity() * (element_bytes + sizeof(entt::entity));
    ++stats.container_count;
}

class EnttWorkload : public sim::Workload {
public:
    EnttWorkload(sim::WorkloadId id, const sim::WorkloadConfig& config) : id_(id), config_(config) {}

    std::uint64_t tick() const noexcept override { return tick_; }
    const sim::WorkloadConfig& config() const noexcept override { return config_; }
    sim::WorkloadId id() const noexcept override { return id_; }
    sim::Architecture architecture() const noexcept override { return sim::Architecture::entt; }

    std::size_t entity_count() const override {
        const auto* entities = registry_.storage<entt::entity>();
        return entities == nullptr ? 0 : static_cast<std::size_t>(entities->free_list());
    }

    void export_positions(std::vector<sim::LogicalPosition>& out) const override {
        out.clear();
        out.reserve(entity_count());
        registry_.view<const Position, const LogicalId>().each([&out](const Position& position, const LogicalId& id) {
            out.push_back(sim::LogicalPosition{id.value, position.x, position.y});
        });
        std::sort(out.begin(), out.end(), [](const sim::LogicalPosition& left, const sim::LogicalPosition& right) {
            return left.logical_id < right.logical_id;
        });
    }

    sim::StorageStats storage_stats() const override {
        sim::StorageStats stats;
        stats.entities = entity_count();
        add_pool_stats<entt::entity>(stats, registry_);
        add_pool_stats<Position>(stats, registry_);
        add_pool_stats<Velocity>(stats, registry_);
        add_pool_stats<LogicalId>(stats, registry_);
        add_pool_stats<Drag>(stats, registry_);
        add_pool_stats<Spin>(stats, registry_);
        add_pool_stats<Heat>(stats, registry_);
        add_pool_stats<Lifetime>(stats, registry_);
        add_pool_stats<Burning>(stats, registry_);
        add_pool_stats<Marked>(stats, registry_);
        add_pool_stats<sim::physics::Body>(stats, registry_);
        add_pool_stats<sim::physics::ContactCache>(stats, registry_);
        stats.fill_ratio = stats.reserved_bytes == 0 ? 0.0
                                                     : static_cast<double>(stats.payload_bytes) /
                                                           static_cast<double>(stats.reserved_bytes);
        return stats;
    }

protected:
    sim::WorkloadId id_;
    sim::WorkloadConfig config_;
    std::uint64_t tick_ = 0;
    entt::registry registry_;
};

class EnttParticles final : public EnttWorkload {
    auto particle_group() { return registry_.group<Position, Velocity, LogicalId, Drag, Spin, Heat>(); }

public:
    explicit EnttParticles(const sim::WorkloadConfig& config) : EnttWorkload(sim::WorkloadId::w2_particles, config) {
        if (config.iteration == sim::Iteration::group) {
            static_cast<void>(particle_group());
        }
        for (std::uint32_t id = 0; id < config.entity_count; ++id) {
            const particles::Spawn spawn = particles::make_particle(config.seed, id, settings_);
            const entt::entity entity = registry_.create();
            registry_.emplace<Position>(entity, spawn.position);
            registry_.emplace<Velocity>(entity, spawn.velocity);
            registry_.emplace<LogicalId>(entity, spawn.id);
            registry_.emplace<Drag>(entity, spawn.drag);
            registry_.emplace<Spin>(entity, spawn.spin);
            registry_.emplace<Heat>(entity, spawn.heat);
        }
    }

    void step() override {
        if (config_.iteration == sim::Iteration::group) {
            step_owning_group();
        } else {
            step_views();
        }
        ++tick_;
    }

private:
    void step_owning_group() {
        const auto group = particle_group();
        group.each([this](Position&, Velocity& velocity, const LogicalId&, const Drag& drag, Spin&, Heat&) {
            particles::accelerate(velocity, drag, settings_);
        });
        const std::uint64_t seed = config_.seed;
        const std::uint64_t tick = tick_;
        group.each([this, seed, tick](Position& position, Velocity& velocity, const LogicalId& id, const Drag&, Spin&,
                                      Heat&) { particles::integrate(position, velocity, id, seed, tick, settings_); });
        group.each([](Position&, Velocity&, const LogicalId&, const Drag&, Spin& spin, Heat&) { particles::spin(spin); });
        group.each([](Position&, const Velocity& velocity, const LogicalId&, const Drag&, Spin&, Heat& heat) {
            particles::heat(heat, velocity);
        });
    }

    void step_views() {
        registry_.view<Velocity, const Drag>().each([this](Velocity& velocity, const Drag& drag) {
            particles::accelerate(velocity, drag, settings_);
        });
        const std::uint64_t seed = config_.seed;
        const std::uint64_t tick = tick_;
        registry_.view<Position, Velocity, const LogicalId>().each(
            [this, seed, tick](Position& position, Velocity& velocity, const LogicalId& id) {
                particles::integrate(position, velocity, id, seed, tick, settings_);
            });
        registry_.view<Spin>().each([](Spin& spin) { particles::spin(spin); });
        registry_.view<Heat, const Velocity>().each(
            [](Heat& heat, const Velocity& velocity) { particles::heat(heat, velocity); });
    }

    particles::Settings settings_;
};

class EnttFlocking final : public EnttWorkload {
public:
    explicit EnttFlocking(const sim::WorkloadConfig& config)
        : EnttWorkload(sim::WorkloadId::w1_flocking, config),
          settings_(flock::make_benchmark_settings(config.entity_count)),
          snapshot_(settings_) {
        for (std::uint32_t id = 0; id < config.entity_count; ++id) {
            const flock::Spawn spawn = flock::make_boid(config.seed, id, settings_);
            const entt::entity entity = registry_.create();
            registry_.emplace<Position>(entity, spawn.position);
            registry_.emplace<Velocity>(entity, spawn.velocity);
            registry_.emplace<LogicalId>(entity, spawn.id);
        }
    }

    void step() override {
        snapshot_.begin(entity_count());
        registry_.view<const Position, const Velocity, const LogicalId>().each(
            [this](const Position& position, const Velocity& velocity, const LogicalId&) {
                snapshot_.add(position, velocity);
            });
        snapshot_.finish(sim::grid_range_count_for(snapshot_.size()));
        std::uint32_t slot = 0;
        const std::uint64_t seed = config_.seed;
        const std::uint64_t tick = tick_;
        registry_.view<const Position, Velocity, const LogicalId>().each(
            [&](const Position&, Velocity& velocity, const LogicalId& id) {
                velocity = flock::steer(snapshot_, slot++, id.value, seed, tick, settings_);
            });
        registry_.view<Position, const Velocity>().each(
            [](Position& position, const Velocity& velocity) { flock::integrate(position, velocity); });
        ++tick_;
    }

    std::optional<std::uint32_t> neighbour_grid_range_count() const noexcept override {
        return snapshot_.grid().range_count();
    }

private:
    flock::Settings settings_;
    flock::Snapshot snapshot_;
};

class EnttPile final : public EnttWorkload {
public:
    explicit EnttPile(const sim::WorkloadConfig& config)
        : EnttPile(config, sim::physics::make_pile_layout(config.seed, config.entity_count, config.changed_chunk_percent)) {}

    void step() override {
        using sim::physics::Body;
        using sim::physics::ContactCache;
        frame_.resize(entity_count());
        std::uint32_t slot = 0;
        const sim::physics::Settings settings = settings_;
        registry_.view<Position, Velocity, Body, LogicalId, ContactCache>().each(
            [&](const Position& position, const Velocity& velocity, const Body& body, const LogicalId& id,
                const ContactCache& cache) {
                frame_.set_body(slot++, sim::physics::make_solver_body(position, velocity, body, id, settings), cache);
            });
        registry_.view<const Position, const Body, const LogicalId>(entt::exclude<Velocity>).each(
            [&](const Position& position, const Body& body, const LogicalId& id) {
                frame_.set_static_body(slot++, sim::physics::make_static_solver_body(position, body, id));
            });
        frame_.finish_bodies();
        frame_.build_grid();
        frame_.find_contacts();
        frame_.order_contacts(core::MergeOrder::canonical);
        frame_.solve(settings_);
        slot = 0;
        registry_.view<Position, Velocity, Body, LogicalId, ContactCache>().each(
            [&](Position& position, Velocity& velocity, const Body&, const LogicalId&, ContactCache& cache) {
                sim::physics::store_body_state(position, velocity, frame_.body(slot));
                cache = frame_.solved_cache(slot);
                ++slot;
            });
        ++tick_;
    }

private:
    EnttPile(const sim::WorkloadConfig& config, const sim::physics::PhysicsLayout& layout)
        : EnttWorkload(sim::WorkloadId::w3_pile, config), settings_(layout.settings), frame_(layout.settings) {
        for (const sim::physics::BodySpec& spec : layout.bodies) {
            const entt::entity entity = registry_.create();
            registry_.emplace<Position>(entity, spec.position);
            registry_.emplace<sim::physics::Body>(entity, spec.body);
            registry_.emplace<LogicalId>(entity, spec.id);
            if (!spec.is_static) {
                registry_.emplace<Velocity>(entity, spec.velocity);
                registry_.emplace<sim::physics::ContactCache>(entity);
            }
        }
    }

    sim::physics::Settings settings_;
    sim::physics::PhysicsFrame frame_;
};

class EnttChurn final : public EnttWorkload {
public:
    explicit EnttChurn(const sim::WorkloadConfig& config)
        : EnttWorkload(sim::WorkloadId::w4_churn, config),
          settings_(churn::make_settings(config.entity_count)),
          next_logical_id_(config.entity_count) {
        for (std::uint32_t id = 0; id < config.entity_count; ++id) {
            create(churn::make_initial(config.seed, id, settings_));
        }
    }

    void step() override {
        collect_decisions();
        run_motion();
        apply_decisions();
        spawn();
        ++tick_;
    }

private:
    void create(const churn::Spawn& spawn) {
        const entt::entity entity = registry_.create();
        registry_.emplace<Position>(entity, spawn.position);
        registry_.emplace<Velocity>(entity, spawn.velocity);
        registry_.emplace<Lifetime>(entity, spawn.lifetime);
        registry_.emplace<LogicalId>(entity, spawn.id);
    }

    void collect_decisions() {
        expired_.clear();
        ignited_.clear();
        extinguished_.clear();
        marked_.clear();
        unmarked_.clear();
        const std::uint64_t seed = config_.seed;
        const std::uint64_t tick = tick_;
        registry_.view<Lifetime>().each([this](entt::entity entity, Lifetime& lifetime) {
            if (churn::age(lifetime)) {
                expired_.push_back(entity);
            }
        });
        registry_.view<const LogicalId>(entt::exclude<Burning>).each(
            [&](entt::entity entity, const LogicalId& id) {
                if (const auto burning = churn::roll_ignite(seed, tick, id, settings_)) {
                    ignited_.emplace_back(entity, *burning);
                }
            });
        registry_.view<Velocity, Burning>().each([this](entt::entity entity, Velocity& velocity, Burning& burning) {
            if (churn::burn(velocity, burning, settings_)) {
                extinguished_.push_back(entity);
            }
        });
        registry_.view<const LogicalId>(entt::exclude<Marked>).each([&](entt::entity entity, const LogicalId& id) {
            if (churn::roll_mark(seed, tick, id, settings_)) {
                marked_.push_back(entity);
            }
        });
        registry_.view<const LogicalId, Marked>().each([&](entt::entity entity, const LogicalId& id) {
            if (churn::roll_unmark(seed, tick, id, settings_)) {
                unmarked_.push_back(entity);
            }
        });
    }

    void run_motion() {
        registry_.view<Position, Velocity>().each(
            [this](Position& position, Velocity& velocity) { churn::move(position, velocity, settings_); });
        registry_.view<Position, const Velocity, Marked>().each(
            [this](Position& position, const Velocity& velocity) { churn::drift(position, velocity, settings_); });
    }

    void apply_decisions() {
        for (const entt::entity entity : expired_) {
            registry_.destroy(entity);
        }
        for (const auto& [entity, burning] : ignited_) {
            if (registry_.valid(entity)) {
                registry_.emplace<Burning>(entity, burning);
            }
        }
        for (const entt::entity entity : extinguished_) {
            if (registry_.valid(entity)) {
                registry_.remove<Burning>(entity);
            }
        }
        for (const entt::entity entity : marked_) {
            if (registry_.valid(entity)) {
                registry_.emplace<Marked>(entity);
            }
        }
        for (const entt::entity entity : unmarked_) {
            if (registry_.valid(entity)) {
                registry_.remove<Marked>(entity);
            }
        }
    }

    void spawn() {
        for (std::uint32_t count = 0; count < settings_.spawn_per_tick; ++count) {
            const std::uint32_t logical_id = next_logical_id_++;
            create(churn::make_spawn(config_.seed, tick_, logical_id, settings_));
        }
    }

    churn::Settings settings_;
    std::uint32_t next_logical_id_;
    std::vector<entt::entity> expired_;
    std::vector<std::pair<entt::entity, Burning>> ignited_;
    std::vector<entt::entity> extinguished_;
    std::vector<entt::entity> marked_;
    std::vector<entt::entity> unmarked_;
};

}

std::unique_ptr<sim::Workload> make_entt_workload(sim::WorkloadId id, const sim::WorkloadConfig& config) {
    if (!sim::iteration_supported(sim::Architecture::entt, id, config.iteration)) {
        return nullptr;
    }
    switch (id) {
    case sim::WorkloadId::w1_flocking:
        return std::make_unique<EnttFlocking>(config);
    case sim::WorkloadId::w2_particles:
        return std::make_unique<EnttParticles>(config);
    case sim::WorkloadId::w3_pile:
        return std::make_unique<EnttPile>(config);
    case sim::WorkloadId::w4_churn:
        return std::make_unique<EnttChurn>(config);
    }
    return nullptr;
}

}
