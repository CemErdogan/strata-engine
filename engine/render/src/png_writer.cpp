#include "strata/render/png_writer.h"

#include <stb_image_write.h>

#include <limits>

namespace strata::render {

std::expected<void, std::string> write_png(const std::string& path, const FrameImage& image) {
    constexpr unsigned channels = 4;
    const unsigned max_dimension = static_cast<unsigned>(std::numeric_limits<int>::max()) / channels;
    if (image.width() == 0 || image.height() == 0 || image.width() > max_dimension ||
        image.height() > max_dimension) {
        return std::unexpected("image dimensions are not writable as PNG");
    }
    const int width = static_cast<int>(image.width());
    const int height = static_cast<int>(image.height());
    const int stride = width * static_cast<int>(channels);
    if (stbi_write_png(path.c_str(), width, height, static_cast<int>(channels), image.data(), stride) == 0) {
        return std::unexpected("cannot write PNG file '" + path + "'");
    }
    return {};
}

}
