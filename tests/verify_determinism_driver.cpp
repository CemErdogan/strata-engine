#include <bit>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string_view>
#include <vector>

#include "commands.h"
#include "strata/ecs/world.h"
#include "strata/sim/input_frame.h"
#include "strata/sim/scene_catalog.h"
#include "strata/sim/scene_registry.h"
#include "strata/sim/scene_run.h"

namespace {

struct PerturbationTarget {
    std::uint64_t seed = 0;
    std::uint32_t threads = 0;
    std::uint64_t tick = 0;
};

std::optional<strata::sim::ComponentEdit> first_float_field_edit(const strata::sim::SceneSimulation& simulation) {
    const strata::ecs::World& world = simulation.world();
    for (std::size_t index = 0; index < world.archetype_count(); ++index) {
        const strata::ecs::Archetype& archetype = world.archetype(index);
        if (archetype.chunk_count() == 0 || archetype.entities(0).empty()) {
            continue;
        }
        for (const strata::ecs::ComponentId component : archetype.component_ids()) {
            const strata::ecs::ComponentReflection* reflection = simulation.reflection().find(component);
            if (reflection == nullptr) {
                continue;
            }
            for (const strata::ecs::FieldInfo& field : reflection->fields) {
                if (field.type == strata::ecs::FieldType::f32) {
                    return strata::sim::ComponentEdit{archetype.entities(0)[0], component, field.offset, field.type,
                                                      std::bit_cast<std::uint32_t>(12345.0F)};
                }
            }
        }
    }
    return std::nullopt;
}

void perturb_one_tick(void* user, strata::sim::SceneSimulation& simulation, std::uint64_t tick,
                      std::uint32_t threads) {
    const PerturbationTarget& target = *static_cast<const PerturbationTarget*>(user);
    if (simulation.config().seed != target.seed || threads != target.threads || tick != target.tick) {
        return;
    }
    if (const auto edit = first_float_field_edit(simulation)) {
        strata::sim::InputFrame frame;
        frame.tick = tick;
        frame.edits.push_back(*edit);
        simulation.apply_input(frame);
    }
}

bool parse_number(std::string_view text, std::uint64_t& out) {
    const auto result = std::from_chars(text.data(), text.data() + text.size(), out);
    return result.ec == std::errc() && result.ptr == text.data() + text.size();
}

}

int main(int argc, char** argv) {
    PerturbationTarget target;
    std::vector<std::string_view> forwarded;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument = argv[index];
        std::uint64_t value = 0;
        if ((argument == "--perturb-seed" || argument == "--perturb-threads" || argument == "--perturb-tick") &&
            index + 1 < argc && parse_number(argv[index + 1], value)) {
            if (argument == "--perturb-seed") {
                target.seed = value;
            } else if (argument == "--perturb-threads") {
                target.threads = static_cast<std::uint32_t>(value);
            } else {
                target.tick = value;
            }
            ++index;
            continue;
        }
        forwarded.push_back(argument);
    }
    if (forwarded.empty() || forwarded.front() != "verify-determinism") {
        std::fprintf(stderr, "usage: verify_determinism_driver verify-determinism ... [--perturb-seed S "
                             "--perturb-threads T --perturb-tick K]\n");
        return 2;
    }
    forwarded.erase(forwarded.begin());
    const strata::sim::SceneCatalog catalog(strata::sim::builtin_scenes());
    const strata::sim::TickPerturbation perturbation{&perturb_one_tick, &target};
    return strata::app::run_verify_determinism_command(forwarded, catalog, perturbation);
}
