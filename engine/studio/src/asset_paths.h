#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace strata::studio {

std::filesystem::path executable_directory();
std::string resolve_asset_path(const std::filesystem::path& executable_dir, std::string_view relative_path,
                               std::string_view fallback_root);
std::string font_path();

}
