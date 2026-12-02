#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <vector>

namespace sf {
class RenderTexture;
}

namespace strata::render {

class Atlas;
struct SpriteBatch;

struct Rgba {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 0;

    friend bool operator==(const Rgba&, const Rgba&) = default;
};

struct PixelRect {
    unsigned x = 0;
    unsigned y = 0;
    unsigned width = 0;
    unsigned height = 0;
};

class FrameImage {
public:
    FrameImage(unsigned width, unsigned height, std::vector<std::uint8_t> pixels);

    unsigned width() const noexcept { return width_; }
    unsigned height() const noexcept { return height_; }
    const std::uint8_t* data() const noexcept { return pixels_.data(); }
    Rgba at(unsigned x, unsigned y) const;

private:
    unsigned width_;
    unsigned height_;
    std::vector<std::uint8_t> pixels_;
};

class FrameTarget {
public:
    FrameTarget(unsigned width, unsigned height);
    ~FrameTarget();
    FrameTarget(const FrameTarget&) = delete;
    FrameTarget& operator=(const FrameTarget&) = delete;

    unsigned width() const noexcept { return width_; }
    unsigned height() const noexcept { return height_; }
    bool context_created() const noexcept;

    std::expected<void, std::string> clear(Rgba color);
    std::expected<void, std::string> fill_rectangle(PixelRect rectangle, Rgba color);
    std::expected<void, std::string> draw(const SpriteBatch& batch, const Atlas& atlas);
    std::expected<FrameImage, std::string> read_back();
    std::expected<void, std::string> present();
    std::expected<sf::RenderTexture*, std::string> native_texture();

private:
    struct Impl;

    std::expected<void, std::string> ensure_created();

    unsigned width_;
    unsigned height_;
    std::unique_ptr<Impl> impl_;
};

}
