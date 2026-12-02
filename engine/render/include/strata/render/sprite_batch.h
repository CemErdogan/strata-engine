#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "strata/render/frame_target.h"

namespace strata::render {

struct Vertex {
    float x = 0.0F;
    float y = 0.0F;
    Rgba color;
    float u = 0.0F;
    float v = 0.0F;
};

enum class Layer : std::uint8_t { grid, ground, glow, scene, top, highlight, overlay };

enum class TextureId : std::uint8_t { atlas };

enum class BlendKind : std::uint8_t { alpha, additive };

inline constexpr std::size_t layer_count = 7;
inline constexpr std::size_t texture_count = 1;

constexpr BlendKind blend_of(Layer layer) noexcept {
    return layer == Layer::glow ? BlendKind::additive : BlendKind::alpha;
}

struct SpriteBatch {
    using LayerBuckets = std::array<std::vector<Vertex>, layer_count>;

    std::array<LayerBuckets, texture_count> textures;

    std::vector<Vertex>& bucket(TextureId texture, Layer layer) noexcept {
        return textures[static_cast<std::size_t>(texture)][static_cast<std::size_t>(layer)];
    }
    const std::vector<Vertex>& bucket(TextureId texture, Layer layer) const noexcept {
        return textures[static_cast<std::size_t>(texture)][static_cast<std::size_t>(layer)];
    }

    void clear() {
        for (LayerBuckets& buckets : textures) {
            for (std::vector<Vertex>& vertices : buckets) {
                vertices.clear();
            }
        }
    }

    std::size_t vertex_count(TextureId texture) const noexcept {
        std::size_t total = 0;
        for (const std::vector<Vertex>& vertices : textures[static_cast<std::size_t>(texture)]) {
            total += vertices.size();
        }
        return total;
    }

    std::size_t vertex_count() const noexcept {
        std::size_t total = 0;
        for (std::size_t texture = 0; texture < texture_count; ++texture) {
            total += vertex_count(static_cast<TextureId>(texture));
        }
        return total;
    }

    std::size_t draw_call_count(TextureId texture) const noexcept {
        std::size_t calls = 0;
        bool open = false;
        BlendKind current = BlendKind::alpha;
        for (std::size_t layer = 0; layer < layer_count; ++layer) {
            if (textures[static_cast<std::size_t>(texture)][layer].empty()) {
                continue;
            }
            const BlendKind blend = blend_of(static_cast<Layer>(layer));
            if (!open || blend != current) {
                ++calls;
                open = true;
                current = blend;
            }
        }
        return calls;
    }

    std::size_t draw_call_count() const noexcept {
        std::size_t calls = 0;
        for (std::size_t texture = 0; texture < texture_count; ++texture) {
            calls += draw_call_count(static_cast<TextureId>(texture));
        }
        return calls;
    }

    bool empty() const noexcept { return vertex_count() == 0; }
};

}
