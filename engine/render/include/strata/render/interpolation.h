#pragma once

#include <cstdint>
#include <vector>

#include "strata/sim/draw_list.h"

namespace strata::render {

inline constexpr float maximum_interpolation_distance = 32.0F;

class InterpolationTable {
public:
    void build(const sim::DrawList& previous);
    const sim::DrawItem* find(const sim::DrawList& previous, ecs::Entity entity) const noexcept;

private:
    std::vector<std::uint32_t> slot_by_entity_index_;
};

void interpolate_draw_list(const sim::DrawList& previous, const sim::DrawList& current, float alpha,
                           InterpolationTable& table, sim::DrawList& out);

}
