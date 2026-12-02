#pragma once

#include "strata/core/vec2.h"

namespace strata::core {

struct Aabb {
    Vec2 min{};
    Vec2 max{};

    friend constexpr bool operator==(const Aabb&, const Aabb&) = default;
};

constexpr Aabb aabb_from_center(Vec2 center, Vec2 half_extents) noexcept {
    return {center - half_extents, center + half_extents};
}

constexpr Vec2 aabb_center(const Aabb& box) noexcept { return (box.min + box.max) * 0.5F; }
constexpr Vec2 aabb_size(const Aabb& box) noexcept { return box.max - box.min; }

constexpr float aabb_area(const Aabb& box) noexcept {
    const Vec2 size = aabb_size(box);
    return size.x * size.y;
}

constexpr bool aabb_valid(const Aabb& box) noexcept {
    return box.min.x <= box.max.x && box.min.y <= box.max.y;
}

constexpr bool aabb_contains(const Aabb& box, Vec2 point) noexcept {
    return point.x >= box.min.x && point.x <= box.max.x && point.y >= box.min.y &&
           point.y <= box.max.y;
}

constexpr bool aabb_contains(const Aabb& outer, const Aabb& inner) noexcept {
    return aabb_contains(outer, inner.min) && aabb_contains(outer, inner.max);
}

constexpr bool aabb_overlaps(const Aabb& a, const Aabb& b) noexcept {
    return a.min.x <= b.max.x && a.max.x >= b.min.x && a.min.y <= b.max.y && a.max.y >= b.min.y;
}

constexpr Aabb aabb_union(const Aabb& a, const Aabb& b) noexcept {
    return {{a.min.x < b.min.x ? a.min.x : b.min.x, a.min.y < b.min.y ? a.min.y : b.min.y},
            {a.max.x > b.max.x ? a.max.x : b.max.x, a.max.y > b.max.y ? a.max.y : b.max.y}};
}

constexpr Aabb aabb_expanded(const Aabb& box, float margin) noexcept {
    return {{box.min.x - margin, box.min.y - margin}, {box.max.x + margin, box.max.y + margin}};
}

}
