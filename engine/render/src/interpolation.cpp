#include "strata/render/interpolation.h"

#include <algorithm>
#include <cstddef>

namespace strata::render {
namespace {

constexpr std::uint32_t empty_slot = 0;

bool within_jump_limit(float from, float to) noexcept {
    const float delta = to - from;
    return delta <= maximum_interpolation_distance && delta >= -maximum_interpolation_distance;
}

}

void InterpolationTable::build(const sim::DrawList& previous) {
    std::uint32_t highest = 0;
    for (std::size_t slot = std::min(previous.fixed_count, previous.items.size()); slot < previous.items.size();
         ++slot) {
        if (!previous.items[slot].entity.is_null()) {
            highest = std::max(highest, previous.items[slot].entity.index);
        }
    }
    slot_by_entity_index_.assign(previous.items.empty() ? 0 : static_cast<std::size_t>(highest) + 1, empty_slot);
    for (std::size_t slot = std::min(previous.fixed_count, previous.items.size()); slot < previous.items.size();
         ++slot) {
        if (!previous.items[slot].entity.is_null()) {
            slot_by_entity_index_[previous.items[slot].entity.index] = static_cast<std::uint32_t>(slot) + 1;
        }
    }
}

const sim::DrawItem* InterpolationTable::find(const sim::DrawList& previous, ecs::Entity entity) const noexcept {
    if (entity.index >= slot_by_entity_index_.size()) {
        return nullptr;
    }
    const std::uint32_t slot = slot_by_entity_index_[entity.index];
    if (slot == empty_slot) {
        return nullptr;
    }
    const sim::DrawItem& candidate = previous.items[slot - 1];
    return candidate.entity == entity ? &candidate : nullptr;
}

void interpolate_draw_list(const sim::DrawList& previous, const sim::DrawList& current, float alpha,
                           InterpolationTable& table, sim::DrawList& out) {
    out.items.resize(current.items.size());
    out.static_count = current.static_count;
    out.fixed_count = current.fixed_count;
    out.static_revision = current.static_revision;
    const std::size_t fixed = std::min(current.fixed_count, current.items.size());
    std::copy(current.items.begin(), current.items.begin() + static_cast<std::ptrdiff_t>(fixed), out.items.begin());
    bool table_built = false;
    for (std::size_t index = fixed; index < current.items.size(); ++index) {
        const sim::DrawItem& item = current.items[index];
        sim::DrawItem& drawn = out.items[index];
        drawn = item;
        const sim::DrawItem* before = nullptr;
        if (index < previous.items.size() && previous.items[index].entity == item.entity) {
            before = &previous.items[index];
        } else {
            if (!table_built) {
                table.build(previous);
                table_built = true;
            }
            before = table.find(previous, item.entity);
        }
        if (before == nullptr || !within_jump_limit(before->x, item.x) || !within_jump_limit(before->y, item.y)) {
            continue;
        }
        drawn.x = before->x + (item.x - before->x) * alpha;
        drawn.y = before->y + (item.y - before->y) * alpha;
    }
}

}
