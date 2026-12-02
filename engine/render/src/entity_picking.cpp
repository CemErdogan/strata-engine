#include "strata/render/entity_picking.h"

#include <algorithm>

#include "strata/render/scene_metrics.h"

namespace strata::render {

std::optional<ecs::Entity> pick_nearest(const sim::DrawList& list, const Camera& camera, Point2 cursor_pixel,
                                        unsigned target_width, unsigned target_height) noexcept {
    std::optional<ecs::Entity> best;
    float best_distance_squared = 0.0F;
    for (const sim::DrawItem& item : list.items) {
        if (item.entity.is_null()) {
            continue;
        }
        const Point2 center = world_to_pixel(camera, Point2{item.x, item.y}, target_width, target_height);
        const float dx = center.x - cursor_pixel.x;
        const float dy = center.y - cursor_pixel.y;
        const float distance_squared = dx * dx + dy * dy;
        const float reach = on_screen_half_size(item, camera) + pick_slop_pixels;
        if (distance_squared > reach * reach) {
            continue;
        }
        const bool better = !best || distance_squared < best_distance_squared ||
                            (distance_squared == best_distance_squared && item.entity.index < best->index);
        if (better) {
            best = item.entity;
            best_distance_squared = distance_squared;
        }
    }
    return best;
}

}
