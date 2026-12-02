#include <cstdio>

#include "commands.h"
#include "exit_codes.h"
#include "strata/core/info_json.h"

namespace strata::app {

int run_info_command(std::span<const std::string_view> arguments) {
    if (!arguments.empty()) {
        std::fprintf(stderr, "strata: info takes no arguments, got '%.*s'\n",
                     static_cast<int>(arguments.front().size()), arguments.front().data());
        return exit_usage;
    }
    const std::string json = core::info_json();
    std::fwrite(json.data(), 1, json.size(), stdout);
    return exit_ok;
}

}
