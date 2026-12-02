#include "strata/render/frame_target.h"

#include <SFML/Graphics/BlendMode.hpp>
#include <SFML/Graphics/Color.hpp>
#include <SFML/Window/ContextSettings.hpp>
#include <SFML/Graphics/Image.hpp>
#include <SFML/Graphics/RectangleShape.hpp>
#include <SFML/Graphics/RenderTexture.hpp>
#include <SFML/Graphics/PrimitiveType.hpp>
#include <SFML/Graphics/RenderStates.hpp>
#include <SFML/Graphics/Texture.hpp>
#include <SFML/Graphics/Vertex.hpp>
#include <SFML/Graphics/VertexArray.hpp>
#include <SFML/System/Vector2.hpp>

#include <cstddef>
#include <cstring>
#include <span>
#include <utility>

#include "strata/render/atlas.h"
#include "strata/render/sprite_batch.h"

namespace strata::render {
namespace {

sf::Color to_sf(Rgba color) {
    return sf::Color(color.r, color.g, color.b, color.a);
}

static_assert(sizeof(Vertex) == sizeof(sf::Vertex));
static_assert(offsetof(Vertex, x) == offsetof(sf::Vertex, position));
static_assert(offsetof(Vertex, color) == offsetof(sf::Vertex, color));
static_assert(offsetof(Vertex, u) == offsetof(sf::Vertex, texCoords));
static_assert(sizeof(Rgba) == sizeof(sf::Color));

}

struct FrameTarget::Impl {
    sf::RenderTexture texture;
    sf::Texture atlas_texture;
    const Atlas* uploaded_atlas = nullptr;
    sf::VertexArray vertices{sf::PrimitiveType::Triangles};
};

FrameImage::FrameImage(unsigned width, unsigned height, std::vector<std::uint8_t> pixels)
    : width_(width), height_(height), pixels_(std::move(pixels)) {}

Rgba FrameImage::at(unsigned x, unsigned y) const {
    const std::size_t offset = (static_cast<std::size_t>(y) * width_ + x) * 4;
    return Rgba{pixels_[offset], pixels_[offset + 1], pixels_[offset + 2], pixels_[offset + 3]};
}

FrameTarget::FrameTarget(unsigned width, unsigned height) : width_(width), height_(height) {}

FrameTarget::~FrameTarget() = default;

bool FrameTarget::context_created() const noexcept {
    return impl_ != nullptr;
}

std::expected<void, std::string> FrameTarget::ensure_created() {
    if (impl_) {
        return {};
    }
    auto created = std::make_unique<Impl>();
    const sf::ContextSettings settings;
    if (!created->texture.resize(sf::Vector2u(width_, height_), settings)) {
        return std::unexpected("cannot create off-screen render target");
    }
    created->texture.setSmooth(false);
    impl_ = std::move(created);
    return {};
}

std::expected<void, std::string> FrameTarget::clear(Rgba color) {
    if (auto created = ensure_created(); !created) {
        return created;
    }
    impl_->texture.clear(to_sf(color));
    return {};
}

std::expected<void, std::string> FrameTarget::fill_rectangle(PixelRect rectangle, Rgba color) {
    if (auto created = ensure_created(); !created) {
        return created;
    }
    sf::RectangleShape shape(
        sf::Vector2f(static_cast<float>(rectangle.width), static_cast<float>(rectangle.height)));
    shape.setPosition(sf::Vector2f(static_cast<float>(rectangle.x), static_cast<float>(rectangle.y)));
    shape.setFillColor(to_sf(color));
    impl_->texture.draw(shape);
    return {};
}

namespace {

void submit_run(sf::RenderTexture& target, const sf::Texture& atlas, const sf::VertexArray& vertices,
                std::size_t first, std::size_t end, BlendKind blend) {
    if (end <= first) {
        return;
    }
    sf::RenderStates states(&atlas);
    if (blend == BlendKind::additive) {
        states.blendMode = sf::BlendAdd;
    }
    target.draw(&vertices[first], end - first, sf::PrimitiveType::Triangles, states);
}

}

std::expected<void, std::string> FrameTarget::draw(const SpriteBatch& batch, const Atlas& atlas) {
    if (auto created = ensure_created(); !created) {
        return created;
    }
    if (impl_->uploaded_atlas != &atlas) {
        if (!impl_->atlas_texture.resize(sf::Vector2u(atlas.width(), atlas.height()))) {
            return std::unexpected("cannot create the atlas texture");
        }
        impl_->atlas_texture.update(atlas.pixels());
        impl_->atlas_texture.setSmooth(false);
        impl_->uploaded_atlas = &atlas;
    }
    for (std::size_t texture = 0; texture < texture_count; ++texture) {
        const TextureId id = static_cast<TextureId>(texture);
        const std::size_t total = batch.vertex_count(id);
        if (total == 0) {
            continue;
        }
        impl_->vertices.resize(total);
        std::size_t offset = 0;
        std::size_t run_start = 0;
        BlendKind run_blend = BlendKind::alpha;
        for (std::size_t layer = 0; layer < layer_count; ++layer) {
            const std::vector<Vertex>& bucket = batch.textures[texture][layer];
            if (bucket.empty()) {
                continue;
            }
            const BlendKind blend = blend_of(static_cast<Layer>(layer));
            if (blend != run_blend && offset > run_start) {
                submit_run(impl_->texture, impl_->atlas_texture, impl_->vertices, run_start, offset, run_blend);
                run_start = offset;
            }
            run_blend = blend;
            std::memcpy(&impl_->vertices[offset], bucket.data(), bucket.size() * sizeof(Vertex));
            offset += bucket.size();
        }
        submit_run(impl_->texture, impl_->atlas_texture, impl_->vertices, run_start, offset, run_blend);
    }
    return {};
}

std::expected<void, std::string> FrameTarget::present() {
    if (auto created = ensure_created(); !created) {
        return created;
    }
    impl_->texture.display();
    return {};
}

std::expected<sf::RenderTexture*, std::string> FrameTarget::native_texture() {
    if (auto created = ensure_created(); !created) {
        return std::unexpected(created.error());
    }
    return &impl_->texture;
}

std::expected<FrameImage, std::string> FrameTarget::read_back() {
    if (auto created = ensure_created(); !created) {
        return std::unexpected(created.error());
    }
    impl_->texture.display();
    const sf::Image image = impl_->texture.getTexture().copyToImage();
    const std::uint8_t* data = image.getPixelsPtr();
    return FrameImage(width_, height_,
                      std::vector<std::uint8_t>(data, data + static_cast<std::size_t>(width_) * height_ * 4));
}

}
