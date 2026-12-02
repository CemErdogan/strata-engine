#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace strata::render {

enum class Tile : std::uint8_t {
    disc,
    box,
    soft_dot,
    ring,
    arrow,
    dart,
    kite,
    chevron,
    disc_large,
    dart_large,
    kite_large,
    chevron_large,
    glow_large
};

inline constexpr std::size_t tile_count = 13;

struct TileRegion {
    float u_min = 0.0F;
    float v_min = 0.0F;
    float u_max = 0.0F;
    float v_max = 0.0F;
};

class Atlas {
public:
    static constexpr unsigned tile_size = 32;
    static constexpr unsigned large_tile_size = 128;
    static constexpr unsigned columns = 4;
    static constexpr unsigned rows = 2;
    static constexpr unsigned large_columns = 4;
    static constexpr unsigned large_rows = 2;
    static constexpr unsigned large_origin_y = tile_size * rows;
    static constexpr unsigned atlas_width = large_tile_size * large_columns;
    static constexpr unsigned atlas_height = large_origin_y + large_tile_size * large_rows;
    static constexpr float large_tile_threshold_pixels = static_cast<float>(tile_size) * 0.5F;

    Atlas();

    unsigned width() const noexcept { return atlas_width; }
    unsigned height() const noexcept { return atlas_height; }
    const std::uint8_t* pixels() const noexcept { return pixels_.data(); }
    std::size_t byte_count() const noexcept { return pixels_.size(); }
    TileRegion region(Tile tile) const noexcept { return regions_[static_cast<std::size_t>(tile)]; }
    TileRegion solid() const noexcept { return solid_; }
    std::uint8_t alpha_at(unsigned x, unsigned y) const noexcept { return pixels_[(y * atlas_width + x) * 4 + 3]; }

private:
    std::vector<std::uint8_t> pixels_;
    std::array<TileRegion, tile_count> regions_{};
    TileRegion solid_;
};

}
