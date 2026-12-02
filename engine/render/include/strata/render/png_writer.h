#pragma once

#include <expected>
#include <string>

#include "strata/render/frame_target.h"

namespace strata::render {

std::expected<void, std::string> write_png(const std::string& path, const FrameImage& image);

}
