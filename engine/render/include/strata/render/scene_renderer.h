#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <vector>

#include "strata/ecs/entity.h"
#include "strata/render/atlas.h"
#include "strata/render/camera.h"
#include "strata/render/debug_overlay.h"
#include "strata/render/frame_target.h"
#include "strata/render/interpolation.h"
#include "strata/render/sprite_batch.h"
#include "strata/sim/draw_list.h"

namespace strata::render {

struct SceneDrawOptions {
    std::optional<ecs::Entity> highlighted;
    const DebugOverlay* overlay = nullptr;
    bool grid = false;
    float extent_width = 0.0F;
    float extent_height = 0.0F;
};

sim::DrawView visible_world(const Camera& camera, unsigned target_width, unsigned target_height) noexcept;

class SceneRenderer {
public:
    SceneRenderer();

    void build(const sim::DrawList& list, const Camera& camera, unsigned target_width, unsigned target_height,
               const SceneDrawOptions& options);
    const SpriteBatch& batch() const noexcept { return batch_; }
    const Atlas& atlas() const noexcept { return atlas_; }
    std::size_t static_rebuild_count() const noexcept { return static_rebuilds_; }

    std::expected<void, std::string> draw(FrameTarget& target, const sim::DrawList& list, const Camera& camera,
                                          const SceneDrawOptions& options);

private:
    struct StaticKey {
        std::uint64_t revision = 0;
        std::size_t count = 0;
        Camera camera;
        unsigned width = 0;
        unsigned height = 0;
        bool valid = false;
    };

    void refresh_static_vertices(const sim::DrawList& list, const Camera& camera, unsigned target_width,
                                 unsigned target_height);

    Atlas atlas_;
    SpriteBatch batch_;
    StaticKey static_key_;
    std::array<std::vector<Vertex>, layer_count> static_vertices_;
    std::size_t static_rebuilds_ = 0;
};

}
