#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

#include "strata/render/atlas.h"
#include "strata/render/camera.h"
#include "strata/render/debug_overlay.h"
#include "strata/render/draw_history.h"
#include "strata/render/entity_picking.h"
#include "strata/render/frame_target.h"
#include "strata/render/interpolation.h"
#include "strata/render/scene_renderer.h"
#include "strata/render/sprite_batch.h"
#include "strata/render/world_grid.h"
#include "strata/render/draw_history.h"
#include "strata/sim/draw_list.h"
#include "strata/sim/fixed_step_loop.h"
#include "scene_catalog_fixture.h"

namespace {

using strata::render::Atlas;
using strata::render::Camera;
using strata::render::Layer;
using strata::render::Rgba;
using strata::render::SceneDrawOptions;
using strata::render::SceneRenderer;
using strata::render::Tile;
using strata::render::TextureId;

strata::sim::DrawItem make_item(std::uint32_t index, float x, float y, float half, strata::sim::ShapeKind shape) {
    strata::sim::DrawItem item;
    item.x = x;
    item.y = y;
    item.half_size = half;
    item.color = strata::sim::Color8{200, 80, 40, 255};
    item.shape = shape;
    item.entity = strata::ecs::Entity{index, 0};
    return item;
}

strata::sim::DrawList make_list(std::uint32_t count) {
    strata::sim::DrawList list;
    for (std::uint32_t index = 0; index < count; ++index) {
        const auto shape = index % 2 == 0 ? strata::sim::ShapeKind::circle : strata::sim::ShapeKind::rectangle;
        list.items.push_back(make_item(index, 10.0F + static_cast<float>(index % 50) * 4.0F,
                                       10.0F + static_cast<float>(index / 50) * 4.0F, 1.5F, shape));
    }
    return list;
}

}

TEST_CASE("the procedural atlas is built from code and is identical every time") {
    const Atlas first;
    const Atlas second;
    REQUIRE(first.byte_count() == second.byte_count());
    CHECK(std::equal(first.pixels(), first.pixels() + first.byte_count(), second.pixels()));
    CHECK(first.width() == 512);
    CHECK(first.height() == 320);
}

TEST_CASE("atlas tiles have the shapes they promise") {
    const Atlas atlas;
    const auto pixel_alpha = [&](Tile tile, float u, float v) {
        const auto region = atlas.region(tile);
        const unsigned x = static_cast<unsigned>(region.u_min - 0.5F + u * 32.0F);
        const unsigned y = static_cast<unsigned>(region.v_min - 0.5F + v * 32.0F);
        return atlas.alpha_at(x, y);
    };
    CHECK(pixel_alpha(Tile::disc, 0.5F, 0.5F) == 255);
    CHECK(pixel_alpha(Tile::disc, 0.01F, 0.01F) == 0);
    CHECK(pixel_alpha(Tile::box, 0.01F, 0.01F) == 255);
    CHECK(pixel_alpha(Tile::box, 0.99F, 0.99F) == 255);
    CHECK(pixel_alpha(Tile::ring, 0.5F, 0.5F) == 0);
    CHECK(pixel_alpha(Tile::ring, 0.96F, 0.5F) > 0);
    CHECK(pixel_alpha(Tile::soft_dot, 0.5F, 0.5F) > pixel_alpha(Tile::soft_dot, 0.8F, 0.5F));
    CHECK(pixel_alpha(Tile::soft_dot, 0.8F, 0.5F) > 0);
    CHECK(pixel_alpha(Tile::arrow, 0.6F, 0.5F) == 255);
    CHECK(pixel_alpha(Tile::arrow, 0.1F, 0.1F) == 0);
    for (std::size_t index = 0; index < strata::render::tile_count; ++index) {
        const auto region = atlas.region(static_cast<Tile>(index));
        CHECK(region.u_min >= 0.0F);
        CHECK(region.v_min >= 0.0F);
        CHECK(region.u_max <= static_cast<float>(atlas.width()));
        CHECK(region.v_max <= static_cast<float>(atlas.height()));
    }
}

TEST_CASE("every entity is one sprite and the whole scene is one draw call") {
    SceneRenderer renderer;
    const strata::sim::DrawList list = make_list(5000);
    Camera camera;
    camera.center_x = 105.0F;
    camera.center_y = 210.0F;
    camera.scale = 1.0F;
    strata::render::DebugOverlay overlay;
    overlay.add_rectangle({0.0F, 0.0F}, {50.0F, 50.0F}, {255, 0, 0, 255});
    overlay.add_arrow({10.0F, 10.0F}, {80.0F, 30.0F}, {0, 255, 255, 255});
    SceneDrawOptions options;
    options.grid = true;
    options.extent_width = 200.0F;
    options.extent_height = 200.0F;
    options.highlighted = list.items[10].entity;
    options.overlay = &overlay;
    renderer.build(list, camera, 600, 600, options);
    const auto& batch = renderer.batch();
    CHECK(batch.bucket(TextureId::atlas, Layer::scene).size() == 5000 * 6);
    CHECK(batch.bucket(TextureId::atlas, Layer::grid).size() > 0);
    CHECK(batch.bucket(TextureId::atlas, Layer::highlight).size() == 6);
    CHECK(batch.bucket(TextureId::atlas, Layer::overlay).size() == (4 + 1 + 1) * 6);
    CHECK(batch.draw_call_count() == 1);
    CHECK(batch.vertex_count() == batch.vertex_count(TextureId::atlas));
}

TEST_CASE("culled entities produce no geometry") {
    SceneRenderer renderer;
    strata::sim::DrawList list;
    list.items.push_back(make_item(0, 5000.0F, 5000.0F, 2.0F, strata::sim::ShapeKind::circle));
    list.items.push_back(make_item(1, 20.0F, 20.0F, 2.0F, strata::sim::ShapeKind::circle));
    Camera camera;
    camera.center_x = 50.0F;
    camera.center_y = 50.0F;
    camera.scale = 2.0F;
    renderer.build(list, camera, 200, 200, SceneDrawOptions{});
    CHECK(renderer.batch().bucket(TextureId::atlas, Layer::scene).size() == 6);
}

TEST_CASE("layers draw in order and a disc has round corners on screen") {
    SceneRenderer renderer;
    strata::render::FrameTarget target(64, 64);
    const Rgba background{10, 10, 10, 255};
    REQUIRE(target.clear(background).has_value());
    strata::sim::DrawList list;
    strata::sim::DrawItem disc = make_item(0, 32.0F, 32.0F, 20.0F, strata::sim::ShapeKind::circle);
    disc.color = strata::sim::Color8{255, 0, 0, 255};
    list.items.push_back(disc);
    strata::render::DebugOverlay overlay;
    overlay.add_line({0.0F, 32.0F}, {64.0F, 32.0F}, {0, 255, 0, 255});
    Camera camera;
    camera.center_x = 32.0F;
    camera.center_y = 32.0F;
    camera.scale = 1.0F;
    SceneDrawOptions options;
    options.overlay = &overlay;
    REQUIRE(renderer.draw(target, list, camera, options).has_value());
    const auto image = target.read_back();
    REQUIRE(image.has_value());
    CHECK(image->at(32, 20) == Rgba{255, 0, 0, 255});
    CHECK(image->at(32, 32) == Rgba{0, 255, 0, 255});
    CHECK(image->at(13, 13) == background);
    CHECK(image->at(2, 2) == background);
}

TEST_CASE("pan and zoom keep the point under the cursor fixed") {
    Camera camera{100.0F, 80.0F, 2.0F};
    const strata::render::Point2 cursor{150.0F, 70.0F};
    const auto before = strata::render::pixel_to_world(camera, cursor, 400, 300);
    strata::render::zoom_about_pixel(camera, cursor, 3.0F, 400, 300);
    const auto after = strata::render::pixel_to_world(camera, cursor, 400, 300);
    CHECK(camera.scale > 2.0F);
    CHECK(after.x == Catch::Approx(before.x).margin(1.0e-3));
    CHECK(after.y == Catch::Approx(before.y).margin(1.0e-3));
    strata::render::zoom_about_pixel(camera, cursor, 1000.0F, 400, 300);
    CHECK(camera.scale == strata::render::maximum_camera_scale);
    strata::render::zoom_about_pixel(camera, cursor, -1000.0F, 400, 300);
    CHECK(camera.scale == strata::render::minimum_camera_scale);
    Camera panned{10.0F, 10.0F, 4.0F};
    strata::render::pan_by_pixels(panned, 8.0F, -4.0F);
    CHECK(panned.center_x == Catch::Approx(8.0F));
    CHECK(panned.center_y == Catch::Approx(11.0F));
}

TEST_CASE("interpolation blends matching entities and leaves the others alone") {
    strata::sim::DrawList previous;
    previous.items.push_back(make_item(0, 0.0F, 0.0F, 1.0F, strata::sim::ShapeKind::circle));
    previous.items.push_back(make_item(1, 10.0F, 10.0F, 1.0F, strata::sim::ShapeKind::circle));
    previous.items.push_back(make_item(2, 0.0F, 0.0F, 1.0F, strata::sim::ShapeKind::circle));
    strata::sim::DrawList current;
    current.items.push_back(make_item(1, 14.0F, 10.0F, 1.0F, strata::sim::ShapeKind::circle));
    current.items.push_back(make_item(0, 2.0F, 4.0F, 1.0F, strata::sim::ShapeKind::circle));
    current.items.push_back(make_item(7, 50.0F, 50.0F, 1.0F, strata::sim::ShapeKind::circle));
    current.items.push_back(make_item(2, 500.0F, 0.0F, 1.0F, strata::sim::ShapeKind::circle));
    strata::render::InterpolationTable table;
    strata::sim::DrawList drawn;
    strata::render::interpolate_draw_list(previous, current, 0.5F, table, drawn);
    REQUIRE(drawn.items.size() == 4);
    CHECK(drawn.items[0].x == Catch::Approx(12.0F));
    CHECK(drawn.items[0].y == Catch::Approx(10.0F));
    CHECK(drawn.items[1].x == Catch::Approx(1.0F));
    CHECK(drawn.items[1].y == Catch::Approx(2.0F));
    CHECK(drawn.items[2].x == 50.0F);
    CHECK(drawn.items[3].x == 500.0F);
    strata::render::interpolate_draw_list(previous, current, 1.0F, table, drawn);
    CHECK(drawn.items[0].x == Catch::Approx(14.0F));
    strata::render::interpolate_draw_list(previous, current, 0.0F, table, drawn);
    CHECK(drawn.items[1].x == Catch::Approx(0.0F));
}

TEST_CASE("a recycled entity index is not interpolated from its previous life") {
    strata::sim::DrawList previous;
    previous.items.push_back(make_item(3, 0.0F, 0.0F, 1.0F, strata::sim::ShapeKind::circle));
    strata::sim::DrawList current;
    strata::sim::DrawItem reborn = make_item(3, 8.0F, 8.0F, 1.0F, strata::sim::ShapeKind::circle);
    reborn.entity.generation = 1;
    current.items.push_back(reborn);
    strata::render::InterpolationTable table;
    strata::sim::DrawList drawn;
    strata::render::interpolate_draw_list(previous, current, 0.5F, table, drawn);
    CHECK(drawn.items[0].x == 8.0F);
}

TEST_CASE("the draw history keeps previous exactly one tick behind current") {
    strata::render::DrawHistory history;
    const auto list_at = [](float x) {
        strata::sim::DrawList list;
        list.items.push_back(make_item(0, x, 0.0F, 1.0F, strata::sim::ShapeKind::circle));
        return list;
    };
    strata::sim::DrawList incoming = list_at(0.0F);
    history.push(0, 1, incoming);
    CHECK(history.previous() == nullptr);
    incoming = list_at(1.0F);
    history.push(1, 1, incoming);
    REQUIRE(history.previous() != nullptr);
    CHECK(history.previous()->items[0].x == 0.0F);
    CHECK(history.current().items[0].x == 1.0F);
    incoming = list_at(1.0F);
    history.push(1, 1, incoming);
    REQUIRE(history.previous() != nullptr);
    CHECK(history.previous()->items[0].x == 0.0F);
    incoming = list_at(5.0F);
    history.push(5, 1, incoming);
    CHECK(history.previous() == nullptr);
    incoming = list_at(6.0F);
    history.push(6, 1, incoming);
    REQUIRE(history.previous() != nullptr);
    incoming = list_at(2.0F);
    history.push(2, 1, incoming);
    CHECK(history.previous() == nullptr);
    incoming = list_at(3.0F);
    history.push(3, 1, incoming);
    REQUIRE(history.previous() != nullptr);
    incoming = list_at(4.0F);
    history.push(4, 2, incoming);
    CHECK(history.previous() == nullptr);
}

TEST_CASE("the world grid is built from quads on the grid layer") {
    const Atlas atlas;
    strata::render::SpriteBatch batch;
    Camera camera{50.0F, 50.0F, 4.0F};
    strata::render::append_world_grid(atlas, camera, 400, 400, 100.0F, 100.0F, batch);
    CHECK(batch.bucket(TextureId::atlas, Layer::grid).size() % 6 == 0);
    CHECK(batch.bucket(TextureId::atlas, Layer::grid).size() > 6 * 10);
    CHECK(batch.bucket(TextureId::atlas, Layer::scene).empty());
    CHECK(batch.draw_call_count() == 1);
}

TEST_CASE("building interpolated frames every tick does not change the hash stream") {
    for (const char* name : {"particles", "swarm"}) {
        const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find(name);
        REQUIRE(scene != nullptr);
        strata::sim::SceneState plain;
        strata::sim::SceneState observed;
        plain.seed = 3;
        observed.seed = 3;
        plain.entity_count = 800;
        plain.parameters = strata::sim::default_parameter_values(*scene);
        observed.parameters = plain.parameters;
        observed.entity_count = 800;
        strata::render::DrawHistory history;
        strata::render::InterpolationTable table;
        SceneRenderer renderer;
        strata::sim::DrawList scratch;
        strata::sim::DrawList drawn;
        for (std::uint64_t tick = 0; tick < 60; ++tick) {
            strata::sim::run_fixed_steps(*scene, plain, 1);
            strata::sim::run_fixed_steps(*scene, observed, 1);
            strata::sim::collect_scene_draw_list(*scene, observed, scratch);
            history.push(observed.tick, 1, scratch);
            if (history.previous() != nullptr) {
                strata::render::interpolate_draw_list(*history.previous(), history.current(), 0.5F, table, drawn);
                renderer.build(drawn, Camera{500.0F, 300.0F, 1.0F}, 640, 480, SceneDrawOptions{});
            }
            const auto plain_hash = strata::sim::scene_state_hash(plain);
            const auto observed_hash = strata::sim::scene_state_hash(observed);
            REQUIRE(plain_hash.has_value());
            REQUIRE(observed_hash.has_value());
            REQUIRE(*plain_hash == *observed_hash);
        }
    }
}

TEST_CASE("the static prefix of a draw list is built once and reused until the camera or the revision changes") {
    strata::sim::DrawList list;
    for (std::uint32_t index = 0; index < 40; ++index) {
        list.items.push_back(strata::sim::DrawItem{10.0F + static_cast<float>(index), 20.0F, 2.0F,
                                                   strata::sim::Color8{90, 90, 120, 255},
                                                   strata::sim::ShapeKind::rectangle, strata::ecs::Entity{0, 0}});
    }
    list.static_count = list.items.size();
    list.fixed_count = list.items.size();
    list.static_revision = 7;
    list.items.push_back(strata::sim::DrawItem{30.0F, 22.0F, 1.0F, strata::sim::Color8{255, 255, 255, 255},
                                               strata::sim::ShapeKind::circle, strata::ecs::Entity{5, 0}});
    Camera camera;
    camera.center_x = 30.0F;
    camera.center_y = 20.0F;
    camera.scale = 4.0F;
    strata::render::SceneRenderer cached;
    strata::render::SceneRenderer plain;
    strata::sim::DrawList uncached = list;
    uncached.static_count = 0;
    cached.build(list, camera, 320, 200, strata::render::SceneDrawOptions{});
    plain.build(uncached, camera, 320, 200, strata::render::SceneDrawOptions{});
    CHECK(cached.static_rebuild_count() == 1);
    CHECK(plain.static_rebuild_count() == 0);
    const auto same_vertices = [&cached, &plain] {
        const auto& left = cached.batch().bucket(strata::render::TextureId::atlas, Layer::scene);
        const auto& right = plain.batch().bucket(strata::render::TextureId::atlas, Layer::scene);
        if (left.size() != right.size()) {
            return false;
        }
        for (std::size_t index = 0; index < left.size(); ++index) {
            if (left[index].x != right[index].x || left[index].y != right[index].y ||
                !(left[index].color == right[index].color)) {
                return false;
            }
        }
        return true;
    };
    CHECK(same_vertices());
    list.items.back().x = 31.0F;
    uncached.items.back().x = 31.0F;
    cached.build(list, camera, 320, 200, strata::render::SceneDrawOptions{});
    plain.build(uncached, camera, 320, 200, strata::render::SceneDrawOptions{});
    CHECK(cached.static_rebuild_count() == 1);
    CHECK(same_vertices());
    camera.scale = 5.0F;
    cached.build(list, camera, 320, 200, strata::render::SceneDrawOptions{});
    plain.build(uncached, camera, 320, 200, strata::render::SceneDrawOptions{});
    CHECK(cached.static_rebuild_count() == 2);
    CHECK(same_vertices());
    list.static_revision = 8;
    cached.build(list, camera, 320, 200, strata::render::SceneDrawOptions{});
    CHECK(cached.static_rebuild_count() == 3);
    cached.build(list, camera, 320, 240, strata::render::SceneDrawOptions{});
    CHECK(cached.static_rebuild_count() == 4);
}

TEST_CASE("interpolation copies the fixed prefix and never matches a moving item against it") {
    strata::sim::DrawList previous;
    strata::sim::DrawList current;
    const strata::sim::Color8 color{200, 200, 200, 255};
    previous.items.push_back(strata::sim::DrawItem{0.0F, 0.0F, 1.0F, color, strata::sim::ShapeKind::rectangle,
                                                   strata::ecs::Entity{0, 0}});
    previous.items.push_back(strata::sim::DrawItem{10.0F, 0.0F, 1.0F, color, strata::sim::ShapeKind::rectangle,
                                                   strata::ecs::Entity{0, 0}});
    previous.items.push_back(strata::sim::DrawItem{50.0F, 50.0F, 1.0F, color, strata::sim::ShapeKind::circle,
                                                   strata::ecs::Entity{3, 0}});
    previous.fixed_count = 2;
    current.items.push_back(strata::sim::DrawItem{4.0F, 0.0F, 1.0F, color, strata::sim::ShapeKind::rectangle,
                                                  strata::ecs::Entity{0, 0}});
    current.items.push_back(strata::sim::DrawItem{52.0F, 50.0F, 1.0F, color, strata::sim::ShapeKind::circle,
                                                  strata::ecs::Entity{3, 0}});
    current.items.push_back(strata::sim::DrawItem{8.0F, 8.0F, 1.0F, color, strata::sim::ShapeKind::circle,
                                                  strata::ecs::Entity{0, 0}});
    current.fixed_count = 1;
    current.static_count = 1;
    current.static_revision = 11;
    strata::render::InterpolationTable table;
    strata::sim::DrawList out;
    strata::render::interpolate_draw_list(previous, current, 0.5F, table, out);
    REQUIRE(out.items.size() == 3);
    CHECK(out.items[0].x == 4.0F);
    CHECK(out.items[1].x == Catch::Approx(51.0F));
    CHECK(out.items[2].x == 8.0F);
    CHECK(out.items[2].y == 8.0F);
    CHECK(out.fixed_count == 1);
    CHECK(out.static_count == 1);
    CHECK(out.static_revision == 11);
}

TEST_CASE("the visible world rectangle follows the camera") {
    Camera camera;
    camera.center_x = 100.0F;
    camera.center_y = 50.0F;
    camera.scale = 2.0F;
    const strata::sim::DrawView view = strata::render::visible_world(camera, 400, 200);
    CHECK(view.min_x == Catch::Approx(0.0F));
    CHECK(view.max_x == Catch::Approx(200.0F));
    CHECK(view.min_y == Catch::Approx(0.0F));
    CHECK(view.max_y == Catch::Approx(100.0F));
    CHECK(view.pixels_per_unit == 2.0F);
}

TEST_CASE("presentation layers keep their order and only the glow layer adds a draw call") {
    SceneRenderer renderer;
    strata::sim::DrawList list;
    list.items.push_back(make_item(0, 20.0F, 20.0F, 2.0F, strata::sim::ShapeKind::circle));
    list.items.push_back(strata::sim::decoration(30.0F, 30.0F, 40.0F, {20, 40, 40, 255}, strata::sim::ShapeKind::rectangle));
    list.items.push_back(
        strata::sim::decoration(30.0F, 30.0F, 6.0F, {255, 255, 255, 80}, strata::sim::ShapeKind::glow, strata::sim::DrawLayer::glow));
    list.items.push_back(strata::sim::ring_item(30.0F, 30.0F, 10.0F, 1.0F, {255, 0, 0, 255}));
    Camera camera{32.0F, 32.0F, 1.0F};
    renderer.build(list, camera, 64, 64, SceneDrawOptions{});
    const auto& batch = renderer.batch();
    CHECK(batch.bucket(TextureId::atlas, Layer::scene).size() == 6);
    CHECK(batch.bucket(TextureId::atlas, Layer::ground).size() == 6);
    CHECK(batch.bucket(TextureId::atlas, Layer::glow).size() == 6);
    CHECK(batch.bucket(TextureId::atlas, Layer::top).size() % 6 == 0);
    CHECK(batch.bucket(TextureId::atlas, Layer::top).size() >= 16 * 6);
    CHECK(batch.draw_call_count() == 3);
    list.items.erase(list.items.begin() + 2);
    renderer.build(list, camera, 64, 64, SceneDrawOptions{});
    CHECK(renderer.batch().draw_call_count() == 1);
}

TEST_CASE("an oriented item turns with its heading and a large disc uses the large tile") {
    SceneRenderer renderer;
    strata::sim::DrawList list;
    const strata::sim::DrawItem dart = make_item(0, 32.0F, 32.0F, 10.0F, strata::sim::ShapeKind::dart);
    list.items.push_back(strata::sim::with_heading(dart, 0.0F, 1.0F, 0.5F));
    list.items.push_back(make_item(1, 32.0F, 32.0F, 30.0F, strata::sim::ShapeKind::circle));
    list.items.push_back(make_item(2, 32.0F, 32.0F, 8.0F, strata::sim::ShapeKind::circle));
    renderer.build(list, Camera{32.0F, 32.0F, 1.0F}, 64, 64, SceneDrawOptions{});
    const auto& vertices = renderer.batch().bucket(TextureId::atlas, Layer::scene);
    REQUIRE(vertices.size() == 18);
    CHECK(vertices[0].x == Catch::Approx(37.0F));
    CHECK(vertices[0].y == Catch::Approx(22.0F));
    CHECK(vertices[1].y == Catch::Approx(42.0F));
    const auto large = renderer.atlas().region(Tile::disc_large);
    const auto small = renderer.atlas().region(Tile::disc);
    CHECK(vertices[6].u == Catch::Approx(large.u_min));
    CHECK(vertices[12].u == Catch::Approx(small.u_min));
}

TEST_CASE("decorations with the null entity are never picked and never index the interpolation table") {
    strata::sim::DrawList previous;
    previous.items.push_back(strata::sim::decoration(0.0F, 0.0F, 50.0F, {}, strata::sim::ShapeKind::glow));
    previous.items.push_back(make_item(4, 10.0F, 10.0F, 1.0F, strata::sim::ShapeKind::circle));
    strata::sim::DrawList current;
    current.items.push_back(make_item(4, 12.0F, 10.0F, 1.0F, strata::sim::ShapeKind::circle));
    current.items.push_back(strata::sim::decoration(2.0F, 0.0F, 50.0F, {}, strata::sim::ShapeKind::glow));
    strata::render::InterpolationTable table;
    strata::sim::DrawList drawn;
    strata::render::interpolate_draw_list(previous, current, 0.5F, table, drawn);
    REQUIRE(drawn.items.size() == 2);
    CHECK(drawn.items[0].x == Catch::Approx(11.0F));
    CHECK(drawn.items[1].x == Catch::Approx(2.0F));
    const Camera camera{0.0F, 0.0F, 1.0F};
    const auto picked = strata::render::pick_nearest(current, camera, strata::render::Point2{50.0F, 50.0F}, 100, 100);
    CHECK_FALSE(picked.has_value());
    const auto entity = strata::render::pick_nearest(current, camera, strata::render::Point2{62.0F, 60.0F}, 100, 100);
    REQUIRE(entity.has_value());
    CHECK(entity->index == 4);
}
