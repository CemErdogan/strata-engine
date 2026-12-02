#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace strata::tests {

struct DecodedImage {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

struct ImageDifference {
    bool comparable = false;
    std::size_t differing_pixels = 0;
    std::size_t total_pixels = 0;
    int largest_channel_difference = 0;

    double differing_fraction() const {
        return total_pixels == 0 ? 1.0 : static_cast<double>(differing_pixels) / static_cast<double>(total_pixels);
    }
};

bool decode_png_file(const std::filesystem::path& path, DecodedImage& out);

ImageDifference compare_images(const DecodedImage& left, const DecodedImage& right, int per_channel_tolerance);

ImageDifference compare_png_files(const std::filesystem::path& left, const std::filesystem::path& right,
                                  int per_channel_tolerance);

bool files_are_byte_identical(const std::filesystem::path& left, const std::filesystem::path& right);

}
