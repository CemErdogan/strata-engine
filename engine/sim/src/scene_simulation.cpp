#include "strata/sim/scene_simulation.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <format>

#include "strata/ecs/command_buffer.h"

namespace strata::sim {

void SceneSimulation::step(jobs::ThreadPool* pool) {
    InputFrame empty;
    empty.tick = world_.tick();
    step(empty, pool);
}

void SceneSimulation::step(const InputFrame& input, jobs::ThreadPool* pool) {
    const std::uint64_t tick = world_.tick();
    apply_input(input);
    scheduler_.run(world_, pool);
    if (!ring_) {
        return;
    }
    InputFrame& stored = input_history_[tick % input_history_.size()];
    if (&stored != &input) {
        stored.tick = tick;
        stored.edits.assign(input.edits.begin(), input.edits.end());
    }
    if (snapshot_settings_.every_tick) {
        ring_->take(world_, &scheduler_);
    }
}

void SceneSimulation::configure_snapshots(const SnapshotSettings& settings) {
    snapshot_settings_ = settings;
    ring_.reset();
    input_history_.clear();
    if (settings.capacity == 0) {
        return;
    }
    ring_ = std::make_unique<ecs::SnapshotRing>(settings.capacity, settings.mode);
    input_history_.resize(static_cast<std::size_t>(settings.capacity) + 1);
    for (InputFrame& frame : input_history_) {
        frame.tick = ~std::uint64_t{0};
    }
    ring_->take(world_, &scheduler_);
}

const ecs::SnapshotSlotStats* SceneSimulation::take_snapshot() {
    if (!ring_) {
        return nullptr;
    }
    return &ring_->take(world_, &scheduler_);
}

std::optional<ecs::SnapshotRestoreStats> SceneSimulation::restore_snapshot(std::uint64_t tick) {
    if (!ring_) {
        return std::nullopt;
    }
    return ring_->restore(world_, &scheduler_, tick);
}

const InputFrame* SceneSimulation::applied_input(std::uint64_t tick) const noexcept {
    if (input_history_.empty()) {
        return nullptr;
    }
    const InputFrame& stored = input_history_[tick % input_history_.size()];
    return stored.tick == tick ? &stored : nullptr;
}

std::size_t SceneSimulation::apply_input(const InputFrame& input) {
    std::size_t applied = 0;
    for (const ComponentEdit& edit : input.edits) {
        if (apply_edit(edit)) {
            ++applied;
        }
    }
    return applied;
}

namespace {

bool bits_fit_field(const ComponentEdit& edit) noexcept {
    const std::uint32_t bytes = ecs::field_type_size(edit.type);
    return bytes >= 8 || (edit.bits >> (8U * bytes)) == 0;
}

bool value_is_finite(const ComponentEdit& edit) noexcept {
    if (edit.type != ecs::FieldType::f32) {
        return true;
    }
    return std::isfinite(std::bit_cast<float>(static_cast<std::uint32_t>(edit.bits)));
}

}

std::expected<void, std::string> SceneSimulation::check_edit_target(const ComponentEdit& edit) const {
    const ecs::ComponentReflection* reflected = reflection_.find(edit.component);
    if (reflected == nullptr) {
        return std::unexpected(std::format("component {} is not in the scene's reflection table", edit.component));
    }
    const bool declared = std::any_of(reflected->fields.begin(), reflected->fields.end(), [&](const ecs::FieldInfo& field) {
        return field.offset == edit.offset && field.type == edit.type;
    });
    if (!declared) {
        return std::unexpected(std::format("component '{}' declares no {} field at offset {}", reflected->name,
                                           ecs::field_type_name(edit.type), edit.offset));
    }
    if (!bits_fit_field(edit)) {
        return std::unexpected(std::format("value {:#x} does not fit the {} field at offset {} of component '{}'",
                                           edit.bits, ecs::field_type_name(edit.type), edit.offset, reflected->name));
    }
    if (!value_is_finite(edit)) {
        return std::unexpected(
            std::format("value of the field at offset {} of component '{}' is not finite", edit.offset, reflected->name));
    }
    return {};
}

bool SceneSimulation::apply_edit(const ComponentEdit& edit) {
    if (edit.component >= world_.components().count() || !world_.alive(edit.entity) ||
        !world_.has_id(edit.entity, edit.component) || !check_edit_target(edit)) {
        return false;
    }
    const std::uint32_t component_size = world_.components().info(edit.component).size;
    const std::uint32_t field_size = ecs::field_type_size(edit.type);
    if (field_size == 0 || edit.offset > component_size || field_size > component_size - edit.offset) {
        return false;
    }
    std::array<std::byte, ecs::max_component_size> scratch{};
    std::memcpy(scratch.data(), world_.get_bytes(edit.entity, edit.component), component_size);
    ecs::write_field_bits(scratch.data(), ecs::FieldInfo{"", edit.type, edit.offset}, edit.bits);
    world_.begin_change_epoch();
    ecs::CommandBuffer buffer = world_.make_command_buffer();
    buffer.at(ecs::CommandKey{}).add_bytes(edit.entity, edit.component, scratch.data());
    world_.apply_commands(buffer);
    return true;
}

}
