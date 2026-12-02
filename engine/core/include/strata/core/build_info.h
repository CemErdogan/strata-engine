#pragma once

#include <span>
#include <string_view>

namespace strata::core {

struct DependencyPin {
    std::string_view name;
    std::string_view tag;
    std::string_view commit;
};

struct BuildInfo {
    std::string_view compiler_id;
    std::string_view compiler_version;
    std::string_view compiler_banner;
    std::string_view build_type;
    std::string_view compile_flags;
    std::string_view engine_module_flags;
    std::string_view sanitizer;
    std::string_view git_commit;
    bool git_dirty = false;
    bool ordered_merge = true;
    std::string_view contact_order = "pair";
};

BuildInfo build_info() noexcept;
std::span<const DependencyPin> dependency_pins() noexcept;

}
