#include "asset_paths.h"

#include <array>
#include <cstdint>
#include <system_error>

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace strata::studio {

std::filesystem::path executable_directory() {
    std::error_code error;
#if defined(__APPLE__)
    std::array<char, 4096> buffer{};
    std::uint32_t size = static_cast<std::uint32_t>(buffer.size());
    if (_NSGetExecutablePath(buffer.data(), &size) == 0) {
        const std::filesystem::path resolved = std::filesystem::canonical(buffer.data(), error);
        if (!error) {
            return resolved.parent_path();
        }
    }
    return {};
#else
    const std::filesystem::path resolved = std::filesystem::read_symlink("/proc/self/exe", error);
    return error ? std::filesystem::path{} : resolved.parent_path();
#endif
}

std::string resolve_asset_path(const std::filesystem::path& executable_dir, std::string_view relative_path,
                               std::string_view fallback_root) {
    if (!executable_dir.empty()) {
        const std::array<std::filesystem::path, 2> candidates = {
            executable_dir / "assets" / std::filesystem::path(relative_path),
            executable_dir.parent_path() / "assets" / std::filesystem::path(relative_path)};
        for (const std::filesystem::path& candidate : candidates) {
            std::error_code error;
            if (std::filesystem::is_regular_file(candidate, error)) {
                return candidate.string();
            }
        }
    }
    return (std::filesystem::path(fallback_root) / std::filesystem::path(relative_path)).string();
}

std::string font_path() {
    return resolve_asset_path(executable_directory(), "fonts/Roboto-Medium.ttf", STRATA_ASSET_DIR);
}

}
