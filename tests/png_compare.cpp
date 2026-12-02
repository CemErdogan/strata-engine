#include "png_compare.h"

#include <stb_image.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace strata::tests {

bool decode_png_file(const std::filesystem::path& path, DecodedImage& out) {
    int channels = 0;
    unsigned char* data = stbi_load(path.string().c_str(), &out.width, &out.height, &channels, 4);
    if (data == nullptr) {
        return false;
    }
    const std::size_t size = static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * 4;
    out.rgba.assign(data, data + size);
    stbi_image_free(data);
    return true;
}

ImageDifference compare_images(const DecodedImage& left, const DecodedImage& right, int per_channel_tolerance) {
    ImageDifference difference;
    if (left.width != right.width || left.height != right.height || left.rgba.size() != right.rgba.size()) {
        return difference;
    }
    difference.comparable = true;
    difference.total_pixels = left.rgba.size() / 4;
    for (std::size_t pixel = 0; pixel < difference.total_pixels; ++pixel) {
        int largest = 0;
        for (std::size_t channel = 0; channel < 4; ++channel) {
            const int a = left.rgba[pixel * 4 + channel];
            const int b = right.rgba[pixel * 4 + channel];
            largest = std::max(largest, std::abs(a - b));
        }
        difference.largest_channel_difference = std::max(difference.largest_channel_difference, largest);
        if (largest > per_channel_tolerance) {
            ++difference.differing_pixels;
        }
    }
    return difference;
}

ImageDifference compare_png_files(const std::filesystem::path& left, const std::filesystem::path& right,
                                  int per_channel_tolerance) {
    DecodedImage first;
    DecodedImage second;
    if (!decode_png_file(left, first) || !decode_png_file(right, second)) {
        return ImageDifference{};
    }
    return compare_images(first, second, per_channel_tolerance);
}

bool files_are_byte_identical(const std::filesystem::path& left, const std::filesystem::path& right) {
    std::ifstream first(left, std::ios::binary);
    std::ifstream second(right, std::ios::binary);
    if (!first || !second) {
        return false;
    }
    return std::equal(std::istreambuf_iterator<char>(first), std::istreambuf_iterator<char>(),
                      std::istreambuf_iterator<char>(second), std::istreambuf_iterator<char>());
}

}
