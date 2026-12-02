#include "strata/baseline/oop_workloads.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

#include "strata/core/merge_order.h"
#include "strata/core/pcg32.h"
#include "strata/core/vec2.h"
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

inline constexpr std::uint64_t allocation_shuffle_stream = 0x6f6f705f68656170ULL;

std::vector<std::uint32_t> allocation_order(std::uint32_t count, std::uint64_t seed, sim::HeapOrder heap_order) {
    std::vector<std::uint32_t> order(count);
    std::iota(order.begin(), order.end(), 0U);
    if (heap_order == sim::HeapOrder::sequential) {
        return order;
    }
    core::Pcg32 random(seed, allocation_shuffle_stream);
    for (std::uint32_t remaining = count; remaining > 1; --remaining) {
        std::swap(order[remaining - 1], order[random.next_u32() % remaining]);
    }
    return order;
}

struct UpdateContext {
    std::uint64_t seed = 0;
    std::uint64_t tick = 0;
    std::uint32_t slot = 0;
    const particles::Settings* particles = nullptr;
    const flock::Settings* flock_settings = nullptr;
    const flock::Snapshot* flock_snapshot = nullptr;
    const churn::Settings* churn = nullptr;
    const sim::physics::PhysicsFrame* physics_frame = nullptr;
};

class GameObject {
public:
    virtual ~GameObject() = default;

    virtual void update(const UpdateContext& context) = 0;
    virtual std::uint32_t logical_id() const noexcept = 0;
    virtual core::Vec2 position() const noexcept = 0;
};

class Particle final : public GameObject {
public:
    explicit Particle(const particles::Spawn& spawn)
        : position_(spawn.position),
          velocity_(spawn.velocity),
          id_(spawn.id),
          drag_(spawn.drag),
          spin_(spawn.spin),
          heat_(spawn.heat) {}

    void update(const UpdateContext& context) override {
        particles::accelerate(velocity_, drag_, *context.particles);
        particles::integrate(position_, velocity_, id_, context.seed, context.tick, *context.particles);
        particles::spin(spin_);
        particles::heat(heat_, velocity_);
    }

    std::uint32_t logical_id() const noexcept override { return id_.value; }
    core::Vec2 position() const noexcept override { return core::Vec2{position_.x, position_.y}; }

private:
    Position position_;
    Velocity velocity_;
    LogicalId id_;
    Drag drag_;
    Spin spin_;
    Heat heat_;
};

class Boid final : public GameObject {
public:
    explicit Boid(const flock::Spawn& spawn) : position_(spawn.position), velocity_(spawn.velocity), id_(spawn.id) {}

    void update(const UpdateContext& context) override {
        velocity_ = flock::steer(*context.flock_snapshot, context.slot, id_.value, context.seed, context.tick,
                                 *context.flock_settings);
        flock::integrate(position_, velocity_);
    }

    void publish(flock::Snapshot& snapshot) const { snapshot.add(position_, velocity_); }
    std::uint32_t logical_id() const noexcept override { return id_.value; }
    core::Vec2 position() const noexcept override { return core::Vec2{position_.x, position_.y}; }

private:
    Position position_;
    Velocity velocity_;
    LogicalId id_;
};

class ChurnObject final : public GameObject {
public:
    explicit ChurnObject(const churn::Spawn& spawn)
        : position_(spawn.position), velocity_(spawn.velocity), lifetime_(spawn.lifetime), id_(spawn.id) {}

    void update(const UpdateContext& context) override {
        const churn::Settings& settings = *context.churn;
        if (churn::age(lifetime_)) {
            expired_ = true;
            return;
        }
        const bool was_burning = burning_.has_value();
        const bool was_marked = marked_;
        std::optional<Burning> ignite;
        bool extinguish = false;
        if (was_burning) {
            extinguish = churn::burn(velocity_, *burning_, settings);
        } else {
            ignite = churn::roll_ignite(context.seed, context.tick, id_, settings);
        }
        const bool mark = !was_marked && churn::roll_mark(context.seed, context.tick, id_, settings);
        const bool unmark = was_marked && churn::roll_unmark(context.seed, context.tick, id_, settings);
        churn::move(position_, velocity_, settings);
        if (was_marked) {
            churn::drift(position_, velocity_, settings);
        }
        if (ignite) {
            burning_ = ignite;
        }
        if (extinguish) {
            burning_.reset();
        }
        if (mark) {
            marked_ = true;
        }
        if (unmark) {
            marked_ = false;
        }
    }

    bool expired() const noexcept { return expired_; }
    std::uint32_t logical_id() const noexcept override { return id_.value; }
    core::Vec2 position() const noexcept override { return core::Vec2{position_.x, position_.y}; }

private:
    Position position_;
    Velocity velocity_;
    Lifetime lifetime_;
    LogicalId id_;
    std::optional<Burning> burning_;
    bool marked_ = false;
    bool expired_ = false;
};

class RigidObject final : public GameObject {
public:
    explicit RigidObject(const sim::physics::BodySpec& spec)
        : position_(spec.position), velocity_(spec.velocity), body_(spec.body), id_(spec.id), static_(spec.is_static) {}

    void update(const UpdateContext& context) override {
        if (static_) {
            return;
        }
        sim::physics::store_body_state(position_, velocity_, context.physics_frame->body(context.slot));
        cache_ = context.physics_frame->solved_cache(context.slot);
    }

    void publish(sim::physics::PhysicsFrame& frame, std::uint32_t slot, const sim::physics::Settings& settings) const {
        if (static_) {
            frame.set_static_body(slot, sim::physics::make_static_solver_body(position_, body_, id_));
        } else {
            frame.set_body(slot, sim::physics::make_solver_body(position_, velocity_, body_, id_, settings), cache_);
        }
    }

    std::uint32_t logical_id() const noexcept override { return id_.value; }
    core::Vec2 position() const noexcept override { return core::Vec2{position_.x, position_.y}; }

private:
    Position position_;
    Velocity velocity_;
    sim::physics::Body body_;
    LogicalId id_;
    sim::physics::ContactCache cache_;
    bool static_ = false;
};

template <typename Object>
class OopWorkload : public sim::Workload {
public:
    OopWorkload(sim::WorkloadId id, const sim::WorkloadConfig& config) : id_(id), config_(config) {}

    std::uint64_t tick() const noexcept override { return tick_; }
    std::size_t entity_count() const override { return objects_.size(); }
    const sim::WorkloadConfig& config() const noexcept override { return config_; }
    sim::WorkloadId id() const noexcept override { return id_; }
    sim::Architecture architecture() const noexcept override { return sim::Architecture::oop; }

    void export_positions(std::vector<sim::LogicalPosition>& out) const override {
        out.clear();
        out.reserve(objects_.size());
        for (const std::unique_ptr<Object>& object : objects_) {
            const core::Vec2 position = object->position();
            out.push_back(sim::LogicalPosition{object->logical_id(), position.x, position.y});
        }
        std::sort(out.begin(), out.end(), [](const sim::LogicalPosition& left, const sim::LogicalPosition& right) {
            return left.logical_id < right.logical_id;
        });
    }

    sim::StorageStats storage_stats() const override {
        sim::StorageStats stats;
        stats.entities = objects_.size();
        stats.payload_bytes = objects_.size() * sizeof(Object);
        stats.reserved_bytes = stats.payload_bytes + objects_.capacity() * sizeof(std::unique_ptr<Object>);
        stats.container_count = 1;
        stats.fill_ratio = stats.reserved_bytes == 0 ? 0.0
                                                     : static_cast<double>(stats.payload_bytes) /
                                                           static_cast<double>(stats.reserved_bytes);
        return stats;
    }

protected:
    template <typename MakeObject>
    void allocate_objects(std::uint32_t count, MakeObject&& make_object) {
        objects_.resize(count);
        for (const std::uint32_t slot : allocation_order(count, config_.seed, config_.heap_order)) {
            objects_[slot] = make_object(slot);
        }
    }

    UpdateContext make_context() const {
        UpdateContext context;
        context.seed = config_.seed;
        context.tick = tick_;
        return context;
    }

    sim::WorkloadId id_;
    sim::WorkloadConfig config_;
    std::uint64_t tick_ = 0;
    std::vector<std::unique_ptr<Object>> objects_;
};

class OopParticles final : public OopWorkload<Particle> {
public:
    explicit OopParticles(const sim::WorkloadConfig& config) : OopWorkload(sim::WorkloadId::w2_particles, config) {
        allocate_objects(config.entity_count, [&](std::uint32_t id) {
            return std::make_unique<Particle>(particles::make_particle(config.seed, id, settings_));
        });
    }

    void step() override {
        UpdateContext context = make_context();
        context.particles = &settings_;
        for (const std::unique_ptr<Particle>& object : objects_) {
            object->update(context);
        }
        ++tick_;
    }

private:
    particles::Settings settings_;
};

class OopFlocking final : public OopWorkload<Boid> {
public:
    explicit OopFlocking(const sim::WorkloadConfig& config)
        : OopWorkload(sim::WorkloadId::w1_flocking, config),
          settings_(flock::make_benchmark_settings(config.entity_count)),
          snapshot_(settings_) {
        allocate_objects(config.entity_count, [&](std::uint32_t id) {
            return std::make_unique<Boid>(flock::make_boid(config.seed, id, settings_));
        });
    }

    void step() override {
        snapshot_.begin(objects_.size());
        for (const std::unique_ptr<Boid>& object : objects_) {
            object->publish(snapshot_);
        }
        snapshot_.finish(sim::grid_range_count_for(snapshot_.size()));
        UpdateContext context = make_context();
        context.flock_settings = &settings_;
        context.flock_snapshot = &snapshot_;
        for (std::uint32_t slot = 0; slot < objects_.size(); ++slot) {
            context.slot = slot;
            objects_[slot]->update(context);
        }
        ++tick_;
    }

    std::optional<std::uint32_t> neighbour_grid_range_count() const noexcept override {
        return snapshot_.grid().range_count();
    }

private:
    flock::Settings settings_;
    flock::Snapshot snapshot_;
};

class OopPile final : public OopWorkload<RigidObject> {
public:
    explicit OopPile(const sim::WorkloadConfig& config)
        : OopPile(config, sim::physics::make_pile_layout(config.seed, config.entity_count, config.changed_chunk_percent)) {}

    void step() override {
        frame_.resize(objects_.size());
        for (std::uint32_t slot = 0; slot < objects_.size(); ++slot) {
            objects_[slot]->publish(frame_, slot, settings_);
        }
        frame_.finish_bodies();
        frame_.build_grid();
        frame_.find_contacts();
        frame_.order_contacts(core::MergeOrder::canonical);
        frame_.solve(settings_);
        UpdateContext context = make_context();
        context.physics_frame = &frame_;
        for (std::uint32_t slot = 0; slot < objects_.size(); ++slot) {
            context.slot = slot;
            objects_[slot]->update(context);
        }
        ++tick_;
    }

private:
    OopPile(const sim::WorkloadConfig& config, const sim::physics::PhysicsLayout& layout)
        : OopWorkload(sim::WorkloadId::w3_pile, config), settings_(layout.settings), frame_(layout.settings) {
        allocate_objects(static_cast<std::uint32_t>(layout.bodies.size()), [&](std::uint32_t slot) {
            return std::make_unique<RigidObject>(layout.bodies[slot]);
        });
    }

    sim::physics::Settings settings_;
    sim::physics::PhysicsFrame frame_;
};

class OopChurn final : public OopWorkload<ChurnObject> {
public:
    explicit OopChurn(const sim::WorkloadConfig& config)
        : OopWorkload(sim::WorkloadId::w4_churn, config),
          settings_(churn::make_settings(config.entity_count)),
          next_logical_id_(config.entity_count) {
        allocate_objects(config.entity_count, [&](std::uint32_t id) {
            return std::make_unique<ChurnObject>(churn::make_initial(config.seed, id, settings_));
        });
    }

    void step() override {
        UpdateContext context = make_context();
        context.churn = &settings_;
        for (const std::unique_ptr<ChurnObject>& object : objects_) {
            object->update(context);
        }
        std::erase_if(objects_, [](const std::unique_ptr<ChurnObject>& object) { return object->expired(); });
        for (std::uint32_t count = 0; count < settings_.spawn_per_tick; ++count) {
            const std::uint32_t logical_id = next_logical_id_++;
            objects_.push_back(std::make_unique<ChurnObject>(churn::make_spawn(config_.seed, tick_, logical_id, settings_)));
        }
        ++tick_;
    }

private:
    churn::Settings settings_;
    std::uint32_t next_logical_id_;
};

}

std::unique_ptr<sim::Workload> make_oop_workload(sim::WorkloadId id, const sim::WorkloadConfig& config) {
    if (!sim::iteration_supported(sim::Architecture::oop, id, config.iteration)) {
        return nullptr;
    }
    switch (id) {
    case sim::WorkloadId::w1_flocking:
        return std::make_unique<OopFlocking>(config);
    case sim::WorkloadId::w2_particles:
        return std::make_unique<OopParticles>(config);
    case sim::WorkloadId::w3_pile:
        return std::make_unique<OopPile>(config);
    case sim::WorkloadId::w4_churn:
        return std::make_unique<OopChurn>(config);
    }
    return nullptr;
}

}
