#include "strata/render/scene_renderer.h"

#include <algorithm>

#include "strata/core/math_functions.h"
#include "strata/render/scene_metrics.h"
#include "strata/render/sprite_geometry.h"
#include "strata/render/world_grid.h"

namespace strata::render {
namespace {

constexpr float cull_margin_pixels = 16.0F;
constexpr float highlight_gap_pixels = 3.0F;
constexpr float highlight_thickness_pixels = 2.0F;
constexpr float highlight_minimum_radius_pixels = 6.0F;
constexpr float minimum_half_width_pixels = 0.75F;
constexpr float minimum_ring_band_pixels = 1.25F;
constexpr Rgba highlight_color{255, 214, 64, 255};
constexpr std::size_t vertices_per_sprite = 6;

Rgba to_rgba(sim::Color8 color) noexcept {
    return Rgba{color.r, color.g, color.b, color.a};
}

bool is_visible(Point2 center, float half, unsigned width, unsigned height) noexcept {
    return center.x + half >= -cull_margin_pixels && center.x - half <= static_cast<float>(width) + cull_margin_pixels &&
           center.y + half >= -cull_margin_pixels && center.y - half <= static_cast<float>(height) + cull_margin_pixels;
}

Layer layer_of(sim::DrawLayer layer) noexcept {
    switch (layer) {
    case sim::DrawLayer::ground:
        return Layer::ground;
    case sim::DrawLayer::glow:
        return Layer::glow;
    case sim::DrawLayer::top:
        return Layer::top;
    case sim::DrawLayer::body:
        break;
    }
    return Layer::scene;
}

Tile tile_of(sim::ShapeKind shape, float half_pixels) noexcept {
    const bool large = half_pixels > Atlas::large_tile_threshold_pixels;
    switch (shape) {
    case sim::ShapeKind::circle:
        return large ? Tile::disc_large : Tile::disc;
    case sim::ShapeKind::rectangle:
        return Tile::box;
    case sim::ShapeKind::dart:
        return large ? Tile::dart_large : Tile::dart;
    case sim::ShapeKind::kite:
        return large ? Tile::kite_large : Tile::kite;
    case sim::ShapeKind::chevron:
        return large ? Tile::chevron_large : Tile::chevron;
    case sim::ShapeKind::glow:
        return large ? Tile::glow_large : Tile::soft_dot;
    case sim::ShapeKind::ring:
        break;
    }
    return Tile::ring;
}

struct ItemContext {
    const Atlas* atlas = nullptr;
    const Camera* camera = nullptr;
    unsigned width = 0;
    unsigned height = 0;
};

void append_item(std::array<std::vector<Vertex>, layer_count>& buckets, const ItemContext& context,
                 const sim::DrawItem& item) {
    const Point2 center = world_to_pixel(*context.camera, Point2{item.x, item.y}, context.width, context.height);
    const float half = on_screen_half_size(item, *context.camera);
    std::vector<Vertex>& out = buckets[static_cast<std::size_t>(layer_of(item.layer))];
    const Rgba color = to_rgba(item.color);
    if (sim::is_axis_aligned_square(item)) {
        if (!is_visible(center, half, context.width, context.height)) {
            return;
        }
        if (item.shape == sim::ShapeKind::ring) {
            append_ring(out, context.atlas->solid(), center, half, half, color);
            return;
        }
        append_axis_aligned_sprite(out, context.atlas->region(tile_of(item.shape, half)), center, half, half, color);
        return;
    }
    const float ratio = core::math::sqrt(item.axis_x * item.axis_x + item.axis_y * item.axis_y);
    if (!(ratio > 0.0F)) {
        return;
    }
    const float half_width = std::max(half * ratio, minimum_half_width_pixels);
    if (!is_visible(center, std::max(half, half_width), context.width, context.height)) {
        return;
    }
    if (item.shape == sim::ShapeKind::ring) {
        append_ring(out, context.atlas->solid(), center, half, std::max(half * ratio, minimum_ring_band_pixels), color);
        return;
    }
    const Point2 direction{item.axis_x / ratio, item.axis_y / ratio};
    const Tile tile = tile_of(item.shape, std::max(half, half_width));
    append_oriented_sprite(out, context.atlas->region(tile), center, direction, half, half_width, color);
}

}

sim::DrawView visible_world(const Camera& camera, unsigned target_width, unsigned target_height) noexcept {
    const Point2 low = pixel_to_world(camera, Point2{0.0F, 0.0F}, target_width, target_height);
    const Point2 high = pixel_to_world(
        camera, Point2{static_cast<float>(target_width), static_cast<float>(target_height)}, target_width,
        target_height);
    return sim::DrawView{std::min(low.x, high.x), std::min(low.y, high.y), std::max(low.x, high.x),
                         std::max(low.y, high.y), camera.scale};
}

SceneRenderer::SceneRenderer() = default;

void SceneRenderer::refresh_static_vertices(const sim::DrawList& list, const Camera& camera, unsigned target_width,
                                            unsigned target_height) {
    const std::size_t count = std::min(list.static_count, list.items.size());
    const bool current = static_key_.valid && static_key_.revision == list.static_revision &&
                         static_key_.count == count && static_key_.camera.center_x == camera.center_x &&
                         static_key_.camera.center_y == camera.center_y && static_key_.camera.scale == camera.scale &&
                         static_key_.width == target_width && static_key_.height == target_height;
    if (current) {
        return;
    }
    static_key_ = StaticKey{list.static_revision, count, camera, target_width, target_height, true};
    for (std::vector<Vertex>& vertices : static_vertices_) {
        vertices.clear();
    }
    static_vertices_[static_cast<std::size_t>(Layer::scene)].reserve(count * vertices_per_sprite);
    const ItemContext context{&atlas_, &camera, target_width, target_height};
    for (std::size_t index = 0; index < count; ++index) {
        append_item(static_vertices_, context, list.items[index]);
    }
    ++static_rebuilds_;
}

void SceneRenderer::build(const sim::DrawList& list, const Camera& camera, unsigned target_width,
                          unsigned target_height, const SceneDrawOptions& options) {
    batch_.clear();
    if (options.grid) {
        append_world_grid(atlas_, camera, target_width, target_height, options.extent_width, options.extent_height,
                          batch_);
    }
    SpriteBatch::LayerBuckets& buckets = batch_.textures[static_cast<std::size_t>(TextureId::atlas)];
    const std::size_t static_count = std::min(list.static_count, list.items.size());
    std::vector<Vertex>& scene = buckets[static_cast<std::size_t>(Layer::scene)];
    if (static_count > 0) {
        refresh_static_vertices(list, camera, target_width, target_height);
        for (std::size_t layer = 0; layer < layer_count; ++layer) {
            const std::vector<Vertex>& cached = static_vertices_[layer];
            if (cached.empty()) {
                continue;
            }
            std::vector<Vertex>& bucket = buckets[layer];
            if (layer == static_cast<std::size_t>(Layer::scene)) {
                bucket.reserve(cached.size() + (list.items.size() - static_count) * vertices_per_sprite);
            }
            bucket.insert(bucket.end(), cached.begin(), cached.end());
        }
    } else {
        scene.reserve(list.items.size() * vertices_per_sprite);
    }
    const ItemContext context{&atlas_, &camera, target_width, target_height};
    const sim::DrawItem* highlighted = nullptr;
    for (std::size_t index = static_count; index < list.items.size(); ++index) {
        const sim::DrawItem& item = list.items[index];
        if (options.highlighted && item.entity == *options.highlighted) {
            highlighted = &item;
        }
        append_item(buckets, context, item);
    }
    if (highlighted != nullptr) {
        const Point2 center =
            world_to_pixel(camera, Point2{highlighted->x, highlighted->y}, target_width, target_height);
        const float radius = std::max(on_screen_half_size(*highlighted, camera), highlight_minimum_radius_pixels) +
                             highlight_gap_pixels + highlight_thickness_pixels;
        append_axis_aligned_sprite(batch_.bucket(TextureId::atlas, Layer::highlight), atlas_.region(Tile::ring),
                                   center, radius, radius, highlight_color);
    }
    if (options.overlay != nullptr) {
        append_overlay_geometry(*options.overlay, atlas_, camera, target_width, target_height, batch_);
    }
}

std::expected<void, std::string> SceneRenderer::draw(FrameTarget& target, const sim::DrawList& list,
                                                     const Camera& camera, const SceneDrawOptions& options) {
    build(list, camera, target.width(), target.height(), options);
    return target.draw(batch_, atlas_);
}

}
