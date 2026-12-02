#include "strata/core/build_info.h"

#include <array>

#include "strata/core/build_config.h"
#include "strata/core/git_info.h"

namespace strata::core {
namespace {

constexpr std::array<DependencyPin, build_config::pins.size()> make_pins() {
    std::array<DependencyPin, build_config::pins.size()> result{};
    for (std::size_t index = 0; index < result.size(); ++index) {
        result[index] = DependencyPin{build_config::pins[index].name, build_config::pins[index].tag,
                                      build_config::pins[index].commit};
    }
    return result;
}

constexpr std::array<DependencyPin, build_config::pins.size()> pins = make_pins();

}

BuildInfo build_info() noexcept {
    BuildInfo info;
    info.compiler_id = build_config::compiler_id;
    info.compiler_version = build_config::compiler_version;
    info.compiler_banner = __VERSION__;
    info.build_type = build_config::build_type;
    info.compile_flags = build_config::compile_flags;
    info.engine_module_flags = build_config::engine_module_flags;
    info.sanitizer = build_config::sanitizer;
    info.git_commit = git_state::commit;
    info.git_dirty = git_state::dirty;
    info.ordered_merge = build_config::ordered_merge;
    info.contact_order = build_config::cell_contact_order ? "cell" : "pair";
    return info;
}

std::span<const DependencyPin> dependency_pins() noexcept {
    return pins;
}

}
