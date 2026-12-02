#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "strata/core/merge_order.h"
#include "strata/core/pcg32.h"
#include "strata/ecs/query.h"
#include "strata/ecs/scheduler.h"
#include "strata/ecs/world.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/task_context.h"
#include "strata/jobs/thread_pool.h"
#include "strata/sim/fixed_step_loop.h"
#include "strata/sim/physics_debug.h"
#include "strata/sim/physics_frame.h"
#include "strata/sim/physics_kernels.h"
#include "strata/sim/physics_layouts.h"
#include "strata/sim/physics_systems.h"
#include "scene_catalog_fixture.h"

namespace {

namespace physics = strata::sim::physics;
using physics::BodySpec;
using physics::Contact;
using physics::PhysicsLayout;
using physics::ShapeKind;
using physics::SolverBody;
using strata::core::Vec2;
using strata::sim::workloads::LogicalId;
using strata::sim::workloads::Position;
using strata::sim::workloads::Velocity;

strata::jobs::ThreadPool make_pool(std::uint32_t threads) {
    strata::jobs::PoolOptions options;
    options.thread_count = threads;
    options.record_timing = false;
    return strata::jobs::ThreadPool(options);
}

SolverBody solver_body(ShapeKind shape, Vec2 position, Vec2 half, float inverse_mass, std::uint32_t id) {
    SolverBody body;
    body.shape = shape;
    body.position = position;
    body.half = shape == ShapeKind::circle ? Vec2{half.x, half.x} : half;
    body.inverse_mass = inverse_mass;
    body.friction = 0.5F;
    body.logical_id = id;
    return body;
}

struct PhysicsWorld {
    explicit PhysicsWorld(const PhysicsLayout& layout,
                          strata::core::MergeOrder order = strata::core::build_merge_order,
                          strata::core::ContactOrder contact_order = strata::core::build_contact_order)
        : world(1), workspace(layout.settings) {
        strata::sim::register_physics_types(world, layout.settings);
        strata::sim::create_physics_bodies(world, layout);
        strata::sim::add_physics_systems(world, scheduler, workspace, order, contact_order);
    }

    void step(strata::jobs::ThreadPool* pool = nullptr) { scheduler.run(world, pool); }

    std::vector<std::pair<std::uint32_t, std::pair<Position, Velocity>>> dynamic_state() {
        std::vector<std::pair<std::uint32_t, std::pair<Position, Velocity>>> out;
        strata::ecs::Query<strata::ecs::Read<Position>, strata::ecs::Read<Velocity>, strata::ecs::Read<LogicalId>> query(
            world);
        query.for_each_chunk(world, [&out](const auto& view) {
            const auto positions = view.template read<Position>();
            const auto velocities = view.template read<Velocity>();
            const auto ids = view.template read<LogicalId>();
            for (std::uint32_t row = 0; row < view.size(); ++row) {
                out.push_back({ids[row].value, {positions[row], velocities[row]}});
            }
        });
        std::sort(out.begin(), out.end(), [](const auto& left, const auto& right) { return left.first < right.first; });
        return out;
    }

    strata::ecs::World world;
    strata::ecs::Scheduler scheduler;
    strata::sim::PhysicsWorkspace workspace;
};

PhysicsLayout box_stack_layout(std::uint32_t height) {
    PhysicsLayout layout;
    layout.settings.world_width = 40.0F;
    layout.settings.world_height = 30.0F;
    layout.settings.max_grid_half_extent = 0.9F;
    const float ground_top = layout.settings.world_height - 2.0F;
    for (std::uint32_t level = 0; level < height; ++level) {
        BodySpec spec;
        spec.id = LogicalId{level};
        spec.position = Position{20.0F, ground_top - 0.51F - static_cast<float>(level) * 1.01F};
        spec.body = physics::make_dynamic_body(ShapeKind::box, 0.5F, 0.5F, 1.0F, 0.05F, 0.6F);
        layout.bodies.push_back(spec);
    }
    BodySpec ground;
    ground.id = LogicalId{height};
    ground.is_static = true;
    ground.position = Position{20.0F, layout.settings.world_height - 1.0F};
    ground.body = physics::make_static_box(20.0F, 1.0F, 0.0F, 0.6F);
    layout.bodies.push_back(ground);
    return layout;
}

PhysicsLayout elastic_box_layout(std::uint64_t seed, std::uint32_t columns, std::uint32_t rows, float speed) {
    PhysicsLayout layout;
    layout.settings.world_width = 40.0F;
    layout.settings.world_height = 40.0F;
    layout.settings.gravity_y = 0.0F;
    layout.settings.max_grid_half_extent = 0.9F;
    layout.settings.restitution_threshold = 0.5F;
    std::uint32_t id = 0;
    for (std::uint32_t row = 0; row < rows; ++row) {
        for (std::uint32_t column = 0; column < columns; ++column) {
            strata::core::Pcg32 random(seed, id);
            const float angle = random.next_float_range(0.0F, 6.2831855F);
            BodySpec spec;
            spec.id = LogicalId{id++};
            spec.position = Position{4.0F + static_cast<float>(column) * 2.0F, 4.0F + static_cast<float>(row) * 2.0F};
            spec.velocity = Velocity{speed * strata::core::math::cos(angle), speed * strata::core::math::sin(angle)};
            spec.body = physics::make_dynamic_body(ShapeKind::circle, 0.5F, 0.5F, 1.0F, 1.0F, 0.0F);
            layout.bodies.push_back(spec);
        }
    }
    const float width = layout.settings.world_width;
    const float height = layout.settings.world_height;
    const std::pair<Position, Vec2> walls[] = {
        {Position{width * 0.5F, 1.0F}, Vec2{width * 0.5F, 1.0F}},
        {Position{width * 0.5F, height - 1.0F}, Vec2{width * 0.5F, 1.0F}},
        {Position{1.0F, height * 0.5F}, Vec2{1.0F, height * 0.5F}},
        {Position{width - 1.0F, height * 0.5F}, Vec2{1.0F, height * 0.5F}},
    };
    for (const auto& [position, half] : walls) {
        BodySpec wall;
        wall.id = LogicalId{id++};
        wall.is_static = true;
        wall.position = position;
        wall.body = physics::make_static_box(half.x, half.y, 1.0F, 0.0F);
        layout.bodies.push_back(wall);
    }
    return layout;
}

double kinetic_energy(const std::vector<std::pair<std::uint32_t, std::pair<Position, Velocity>>>& state) {
    double energy = 0.0;
    const double mass = 3.1415927 * 0.25;
    for (const auto& entry : state) {
        const double x = entry.second.second.x;
        const double y = entry.second.second.y;
        energy += 0.5 * mass * (x * x + y * y);
    }
    return energy;
}

std::vector<SolverBody> random_bodies(std::uint64_t seed, std::uint32_t count, physics::Settings& settings) {
    settings.world_width = 60.0F;
    settings.world_height = 50.0F;
    settings.max_grid_half_extent = 0.9F;
    std::vector<SolverBody> bodies;
    strata::core::Pcg32 random(seed, 17);
    for (std::uint32_t id = 0; id < count; ++id) {
        const ShapeKind shape = random.bounded(2) == 0 ? ShapeKind::circle : ShapeKind::box;
        const Vec2 position{random.next_float_range(-3.0F, 63.0F), random.next_float_range(-3.0F, 53.0F)};
        const Vec2 half{random.next_float_range(0.2F, 0.9F), random.next_float_range(0.2F, 0.9F)};
        const float inverse_mass = random.bounded(5) == 0 ? 0.0F : 1.0F;
        bodies.push_back(solver_body(shape, position, half, inverse_mass, id * 7U % (count + 6U)));
    }
    bodies.push_back(solver_body(ShapeKind::circle, bodies[3].position, Vec2{0.5F, 0.5F}, 1.0F, count + 11U));
    bodies.push_back(solver_body(ShapeKind::box, bodies[5].position, Vec2{0.4F, 0.6F}, 1.0F, count + 12U));
    bodies.push_back(solver_body(ShapeKind::box, Vec2{30.0F, 49.0F}, Vec2{30.0F, 1.0F}, 0.0F, count + 13U));
    bodies.push_back(solver_body(ShapeKind::box, Vec2{1.0F, 25.0F}, Vec2{1.0F, 25.0F}, 0.0F, count + 14U));
    bodies.push_back(solver_body(ShapeKind::box, Vec2{30.0F, 20.0F}, Vec2{4.0F, 1.5F}, 0.0F, count + 15U));
    return bodies;
}

std::vector<Contact> brute_force_contacts(const std::vector<SolverBody>& bodies, float margin) {
    std::vector<Contact> contacts;
    for (std::uint32_t first = 0; first < bodies.size(); ++first) {
        for (std::uint32_t second = first + 1; second < bodies.size(); ++second) {
            if (const std::optional<Contact> contact = physics::collide(bodies, first, second, margin)) {
                contacts.push_back(*contact);
            }
        }
    }
    std::sort(contacts.begin(), contacts.end(), physics::LogicalPairOrder{});
    return contacts;
}

bool same_contact(const Contact& left, const Contact& right) {
    return left.body_a == right.body_a && left.body_b == right.body_b && left.logical_a == right.logical_a &&
           left.logical_b == right.logical_b &&
           std::bit_cast<std::uint32_t>(left.normal.x) == std::bit_cast<std::uint32_t>(right.normal.x) &&
           std::bit_cast<std::uint32_t>(left.normal.y) == std::bit_cast<std::uint32_t>(right.normal.y) &&
           std::bit_cast<std::uint32_t>(left.penetration) == std::bit_cast<std::uint32_t>(right.penetration) &&
           std::bit_cast<std::uint32_t>(left.point.x) == std::bit_cast<std::uint32_t>(right.point.x) &&
           std::bit_cast<std::uint32_t>(left.point.y) == std::bit_cast<std::uint32_t>(right.point.y);
}

void load_frame(physics::PhysicsFrame& frame, const std::vector<SolverBody>& bodies) {
    frame.resize(bodies.size());
    for (std::uint32_t slot = 0; slot < bodies.size(); ++slot) {
        if (physics::is_dynamic(bodies[slot])) {
            frame.set_body(slot, bodies[slot], physics::ContactCache{});
        } else {
            frame.set_static_body(slot, bodies[slot]);
        }
    }
    frame.finish_bodies();
}

void require_same_contacts(std::span<const Contact> actual, const std::vector<Contact>& expected) {
    REQUIRE(actual.size() == expected.size());
    for (std::size_t index = 0; index < expected.size(); ++index) {
        INFO("contact " << index);
        REQUIRE(same_contact(actual[index], expected[index]));
    }
}

}

TEST_CASE("contact normals point from the owning body and static bodies never own a contact") {
    const std::vector<SolverBody> bodies = {
        solver_body(ShapeKind::box, Vec2{0.0F, 0.0F}, Vec2{5.0F, 0.5F}, 0.0F, 0),
        solver_body(ShapeKind::circle, Vec2{1.0F, -0.9F}, Vec2{0.5F, 0.5F}, 1.0F, 9),
        solver_body(ShapeKind::box, Vec2{1.8F, -0.9F}, Vec2{0.4F, 0.4F}, 1.0F, 4),
        solver_body(ShapeKind::circle, Vec2{1.0F, -0.9F}, Vec2{0.3F, 0.3F}, 1.0F, 12),
    };
    const auto ground_circle = physics::collide(bodies, 0, 1, 0.02F);
    REQUIRE(ground_circle);
    CHECK(ground_circle->logical_a == 9);
    CHECK(ground_circle->logical_b == 0);
    CHECK(ground_circle->normal.x == 0.0F);
    CHECK(ground_circle->normal.y == 1.0F);
    CHECK(std::fabs(ground_circle->penetration - 0.1F) < 1.0e-5F);
    const auto circle_box = physics::collide(bodies, 1, 2, 0.02F);
    REQUIRE(circle_box);
    CHECK(circle_box->logical_a == 4);
    CHECK(circle_box->normal.x < 0.0F);
    const auto coincident = physics::collide(bodies, 3, 1, 0.02F);
    REQUIRE(coincident);
    CHECK(coincident->logical_a == 9);
    CHECK(coincident->normal.x == 0.0F);
    CHECK(coincident->normal.y == 1.0F);
    CHECK_FALSE(physics::collide(std::vector<SolverBody>{bodies[0], bodies[0]}, 0, 1, 0.02F));
}

TEST_CASE("the grid narrowphase finds exactly the brute force contact set") {
    for (const std::uint64_t seed : {1ULL, 2ULL, 3ULL}) {
        INFO("seed " << seed);
        physics::Settings settings;
        const std::vector<SolverBody> bodies = random_bodies(seed, 1500, settings);
        const std::vector<Contact> expected = brute_force_contacts(bodies, settings.contact_margin);
        CHECK(expected.size() > 500);
        physics::PhysicsFrame sequential(settings);
        load_frame(sequential, bodies);
        sequential.build_grid();
        sequential.find_contacts(strata::core::ContactOrder::pair);
        sequential.order_contacts(strata::core::MergeOrder::canonical, strata::core::ContactOrder::pair);
        require_same_contacts(sequential.contacts(), expected);
        for (const std::uint32_t threads : {1U, 2U, 8U}) {
            INFO("threads " << threads);
            strata::jobs::ThreadPool pool = make_pool(threads);
            physics::PhysicsFrame parallel(settings);
            load_frame(parallel, bodies);
            pool.enter([&parallel](strata::jobs::TaskContext task) {
                parallel.build_grid_parallel(task);
                parallel.find_contacts_parallel(task, strata::core::MergeOrder::canonical, strata::core::ContactOrder::pair);
            });
            parallel.order_contacts(strata::core::MergeOrder::canonical, strata::core::ContactOrder::pair);
            require_same_contacts(parallel.contacts(), expected);
            physics::PhysicsFrame completion(settings);
            load_frame(completion, bodies);
            pool.enter([&completion](strata::jobs::TaskContext task) {
                completion.build_grid_parallel(task);
                completion.find_contacts_parallel(task, strata::core::MergeOrder::completion);
            });
            std::vector<Contact> unordered(completion.contacts().begin(), completion.contacts().end());
            std::sort(unordered.begin(), unordered.end(), physics::LogicalPairOrder{});
            require_same_contacts(unordered, expected);
        }
    }
}

TEST_CASE("a ten high box stack stays standing for 600 ticks") {
    const PhysicsLayout layout = box_stack_layout(10);
    PhysicsWorld world(layout);
    const auto initial = world.dynamic_state();
    for (int tick = 0; tick < 600; ++tick) {
        world.step();
    }
    const auto final_state = world.dynamic_state();
    REQUIRE(final_state.size() == 10);
    float worst_x = 0.0F;
    float worst_y = 0.0F;
    float worst_speed = 0.0F;
    for (std::size_t index = 0; index < final_state.size(); ++index) {
        const Position& start = initial[index].second.first;
        const Position& end = final_state[index].second.first;
        const Velocity& velocity = final_state[index].second.second;
        worst_x = std::max(worst_x, std::fabs(end.x - start.x));
        worst_y = std::max(worst_y, std::fabs(end.y - start.y));
        worst_speed = std::max(worst_speed, std::fabs(velocity.x) + std::fabs(velocity.y));
    }
    INFO("worst x drift " << worst_x << " worst y drift " << worst_y << " worst speed " << worst_speed);
    CHECK(worst_x <= 1.0e-4F);
    CHECK(worst_y <= 0.15F);
    CHECK(worst_speed <= 1.0e-3F);
    for (std::size_t index = 1; index < final_state.size(); ++index) {
        CHECK(final_state[index].second.first.y < final_state[index - 1].second.first.y);
    }
}

TEST_CASE("an elastic closed box of circles keeps its kinetic energy") {
    const PhysicsLayout layout = elastic_box_layout(7, 16, 16, 8.0F);
    PhysicsWorld world(layout);
    const double initial = kinetic_energy(world.dynamic_state());
    double lowest = initial;
    double highest = initial;
    for (int tick = 0; tick < 600; ++tick) {
        world.step();
        const double energy = kinetic_energy(world.dynamic_state());
        lowest = std::min(lowest, energy);
        highest = std::max(highest, energy);
    }
    INFO("initial " << initial << " lowest ratio " << lowest / initial << " highest ratio " << highest / initial);
    CHECK(lowest / initial >= 0.99);
    CHECK(highest / initial <= 1.01);
}

TEST_CASE("the rubble scene exposes read-only physics debug views") {
    const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find("rubble");
    REQUIRE(scene != nullptr);
    strata::sim::SceneState state;
    state.seed = 1;
    state.entity_count = 800;
    strata::sim::run_fixed_steps(*scene, state, 30);
    REQUIRE(state.simulation != nullptr);
    const strata::ecs::World& world = state.simulation->world();
    std::vector<strata::sim::BodyBoundsView> bounds;
    strata::sim::collect_body_bounds(world, bounds);
    CHECK(bounds.size() == world.entity_count());
    CHECK(std::count_if(bounds.begin(), bounds.end(), [](const auto& body) { return body.is_static; }) == 3);
    std::vector<strata::sim::BodyVelocityView> velocities;
    strata::sim::collect_body_velocities(world, velocities);
    CHECK(velocities.size() == 800);
    const physics::PhysicsFrame* frame = strata::sim::scene_physics_frame(*state.simulation);
    REQUIRE(frame != nullptr);
    std::vector<strata::sim::ContactView> contacts;
    strata::sim::collect_contacts(*frame, contacts);
    CHECK(contacts.size() > 500);
    CHECK(std::any_of(contacts.begin(), contacts.end(), [](const auto& contact) { return contact.normal_impulse > 0.0F; }));
    std::vector<strata::sim::GridCellView> cells;
    strata::sim::collect_occupied_grid_cells(*frame, cells);
    std::uint32_t items = 0;
    for (const auto& cell : cells) {
        items += cell.item_count;
        CHECK(cell.max.x > cell.min.x);
    }
    CHECK(items == world.entity_count());
    const strata::sim::SceneDefinition* swarm = strata::tests::builtin_catalog().find("swarm");
    REQUIRE(swarm != nullptr);
    strata::sim::SceneState swarm_state;
    swarm_state.entity_count = 100;
    strata::sim::run_fixed_steps(*swarm, swarm_state, 1);
    CHECK(strata::sim::scene_physics_frame(*swarm_state.simulation) == nullptr);
}

TEST_CASE("the rubble scene has the documented stage layout and is deterministic") {
    const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find("rubble");
    REQUIRE(scene != nullptr);
    strata::sim::SceneState first;
    first.seed = 4;
    first.entity_count = 600;
    strata::sim::run_fixed_steps(*scene, first, 40);
    strata::sim::SceneState second;
    second.seed = 4;
    second.entity_count = 600;
    strata::sim::run_fixed_steps(*scene, second, 40);
    CHECK(first.simulation->world().state_hash() == second.simulation->world().state_hash());
    const strata::ecs::Scheduler& scheduler = first.simulation->scheduler();
    REQUIRE(scheduler.system_count() == 4);
    const std::vector<std::string> names = {"body_gather", "contacts", "solve", "body_integrate"};
    for (std::uint32_t index = 0; index < 4; ++index) {
        CHECK(scheduler.system(index).name == names[index]);
        CHECK(scheduler.layout().stage_of_system[index] == index);
    }
}

TEST_CASE("the completion order physics systems keep every body and find the same first contacts") {
    const PhysicsLayout layout = physics::make_rubble_layout(3, 2500, physics::RubbleParameters{});
    strata::jobs::ThreadPool pool = make_pool(8);
    PhysicsWorld canonical(layout, strata::core::MergeOrder::canonical, strata::core::ContactOrder::pair);
    PhysicsWorld completion(layout, strata::core::MergeOrder::completion);
    canonical.step(&pool);
    completion.step(&pool);
    std::vector<Contact> expected(canonical.workspace.frame.contacts().begin(),
                                  canonical.workspace.frame.contacts().end());
    std::vector<Contact> actual(completion.workspace.frame.contacts().begin(),
                                completion.workspace.frame.contacts().end());
    CHECK(expected.size() > 1000);
    std::sort(actual.begin(), actual.end(), physics::LogicalPairOrder{});
    REQUIRE(actual.size() == expected.size());
    for (std::size_t index = 0; index < expected.size(); ++index) {
        CHECK(contact_key(actual[index]) == contact_key(expected[index]));
    }
    for (int tick = 0; tick < 20; ++tick) {
        completion.step(&pool);
    }
    const auto state = completion.dynamic_state();
    REQUIRE(state.size() == 2500);
    for (std::size_t index = 0; index < state.size(); ++index) {
        CHECK(state[index].first == index);
        CHECK(std::isfinite(state[index].second.first.x));
        CHECK(std::isfinite(state[index].second.first.y));
    }
}

TEST_CASE("cell contact order is the same at every thread count and holds every pair once") {
    for (const std::uint64_t seed : {4ULL, 5ULL}) {
        INFO("seed " << seed);
        physics::Settings settings;
        const std::vector<SolverBody> bodies = random_bodies(seed, 1500, settings);
        const std::vector<Contact> expected = brute_force_contacts(bodies, settings.contact_margin);
        physics::PhysicsFrame sequential(settings);
        load_frame(sequential, bodies);
        sequential.build_grid();
        sequential.find_contacts(strata::core::ContactOrder::cell);
        sequential.order_contacts(strata::core::MergeOrder::canonical, strata::core::ContactOrder::cell);
        const std::vector<Contact> reference(sequential.contacts().begin(), sequential.contacts().end());
        std::vector<Contact> sorted = reference;
        std::sort(sorted.begin(), sorted.end(), physics::LogicalPairOrder{});
        require_same_contacts(sorted, expected);
        CHECK(std::adjacent_find(sorted.begin(), sorted.end(), [](const Contact& left, const Contact& right) {
                  return contact_key(left) == contact_key(right);
              }) == sorted.end());
        CHECK_FALSE(std::is_sorted(reference.begin(), reference.end(), physics::LogicalPairOrder{}));
        for (const std::uint32_t threads : {1U, 2U, 8U, 14U}) {
            INFO("threads " << threads);
            strata::jobs::ThreadPool pool = make_pool(threads);
            physics::PhysicsFrame parallel(settings);
            load_frame(parallel, bodies);
            pool.enter([&parallel](strata::jobs::TaskContext task) {
                parallel.build_grid_parallel(task);
                parallel.find_contacts_parallel(task, strata::core::MergeOrder::canonical, strata::core::ContactOrder::cell);
            });
            parallel.order_contacts(strata::core::MergeOrder::canonical, strata::core::ContactOrder::cell);
            require_same_contacts(parallel.contacts(), reference);
        }
    }
}

TEST_CASE("the physics systems in cell contact order give the same hash stream at every thread count") {
    const PhysicsLayout layout = physics::make_rubble_layout(6, 1500, physics::RubbleParameters{});
    std::vector<std::uint64_t> reference;
    for (const std::uint32_t threads : {1U, 2U, 8U, 14U}) {
        INFO("threads " << threads);
        strata::jobs::ThreadPool pool = make_pool(threads);
        PhysicsWorld world(layout, strata::core::MergeOrder::canonical, strata::core::ContactOrder::cell);
        std::vector<std::uint64_t> stream;
        for (int tick = 0; tick < 40; ++tick) {
            world.step(&pool);
            stream.push_back(world.world.state_hash());
        }
        if (reference.empty()) {
            reference = stream;
        }
        CHECK(stream == reference);
    }
    PhysicsWorld pair(layout, strata::core::MergeOrder::canonical, strata::core::ContactOrder::pair);
    PhysicsWorld cell(layout, strata::core::MergeOrder::canonical, strata::core::ContactOrder::cell);
    for (int tick = 0; tick < 40; ++tick) {
        pair.step();
        cell.step();
    }
    CHECK(pair.world.state_hash() != cell.world.state_hash());
}

TEST_CASE("cell contact order does not depend on the slot numbering of the bodies") {
    physics::Settings settings;
    const std::vector<SolverBody> bodies = random_bodies(9, 1500, settings);
    std::vector<SolverBody> reversed(bodies.rbegin(), bodies.rend());
    std::vector<SolverBody> rotated = bodies;
    std::rotate(rotated.begin(), rotated.begin() + 517, rotated.end());
    std::vector<std::uint64_t> reference;
    const std::vector<const std::vector<SolverBody>*> layouts = {&bodies, &reversed, &rotated};
    for (const std::vector<SolverBody>* layout : layouts) {
        physics::PhysicsFrame frame(settings);
        load_frame(frame, *layout);
        frame.build_grid();
        frame.find_contacts(strata::core::ContactOrder::cell);
        frame.order_contacts(strata::core::MergeOrder::canonical, strata::core::ContactOrder::cell);
        std::vector<std::uint64_t> keys;
        for (const Contact& contact : frame.contacts()) {
            keys.push_back(contact_key(contact));
        }
        CHECK(keys.size() > 500);
        if (reference.empty()) {
            reference = keys;
        }
        CHECK(keys == reference);
    }
}
