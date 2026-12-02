#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "strata/core/merge_order.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/thread_pool.h"
#include "strata/sim/arena_scene.h"
#include "strata/sim/player_input.h"
#include "sample_catalog_fixture.h"
#include "strata/sim/scene_run.h"

namespace {

struct HorizonSpec {
    std::string_view name;
    std::vector<std::uint64_t> seeds;
    std::uint32_t entities = 0;
    std::vector<std::uint64_t> ticks;
    std::vector<std::uint32_t> threads;
};

struct GoldenRow {
    std::uint64_t seed = 0;
    std::uint32_t entities = 0;
    std::uint64_t tick = 0;
    std::uint64_t hash = 0;
};

const HorizonSpec quick_horizon{"quick", {1, 2}, 2000, {1, 10, 60}, {1, 2, 8, 14}};
const HorizonSpec full_horizon{"full", {1, 2, 3}, 0, {600, 3600}, {1, 8, 14}};
const HorizonSpec towers_quick_horizon{"quick", {1, 2}, 2000, {1, 10, 60, 240}, {1, 2, 8, 14}};
const HorizonSpec block_quick_horizon{"quick", {1, 2}, 0, {1, 10, 60, 240, 600}, {1, 2, 8, 14}};
const HorizonSpec garden_full_horizon{"full", {1, 2, 3}, 20000, {600, 3600}, {1, 8, 14}};

std::string golden_stem(std::string_view scene) {
    const bool contact_order_matters = scene == "rubble" || scene == "rubble-towers";
    if (contact_order_matters && strata::core::build_contact_order == strata::core::ContactOrder::pair) {
        return std::string(scene) + "_pairorder";
    }
    return std::string(scene);
}

using StreamSource = std::vector<std::uint64_t> (*)(std::string_view scene, std::uint64_t seed,
                                                    std::uint32_t entities, std::uint64_t ticks, std::uint32_t threads);

std::filesystem::path golden_path(std::string_view scene, std::string_view horizon) {
    return std::filesystem::path(STRATA_GOLDEN_DIR) / (golden_stem(scene) + "_" + std::string(horizon) + ".golden");
}

std::string header_line(std::string_view scene, std::string_view horizon) {
    return "strata-golden format=1 scene=" + std::string(scene) + " horizon=" + std::string(horizon);
}

std::vector<GoldenRow> read_golden(std::string_view scene, std::string_view horizon) {
    std::ifstream stream(golden_path(scene, horizon));
    REQUIRE(stream.good());
    std::string line;
    REQUIRE(std::getline(stream, line));
    REQUIRE(line == header_line(scene, horizon));
    std::vector<GoldenRow> rows;
    while (std::getline(stream, line)) {
        if (line.empty()) {
            continue;
        }
        GoldenRow row;
        unsigned long long seed = 0;
        unsigned long long tick = 0;
        unsigned long long hash = 0;
        unsigned entities = 0;
        const int fields = std::sscanf(line.c_str(), "seed=%llu entities=%u tick=%llu hash=%llx", &seed, &entities,
                                       &tick, &hash);
        INFO(line);
        REQUIRE(fields == 4);
        row.seed = seed;
        row.entities = entities;
        row.tick = tick;
        row.hash = hash;
        rows.push_back(row);
    }
    REQUIRE_FALSE(rows.empty());
    return rows;
}

void write_golden(std::string_view scene, std::string_view horizon, const std::vector<GoldenRow>& rows) {
    std::ofstream stream(golden_path(scene, horizon), std::ios::trunc);
    REQUIRE(stream.good());
    stream << header_line(scene, horizon) << '\n';
    for (const GoldenRow& row : rows) {
        char hash[17];
        std::snprintf(hash, sizeof(hash), "%016llx", static_cast<unsigned long long>(row.hash));
        stream << "seed=" << row.seed << " entities=" << row.entities << " tick=" << row.tick << " hash=" << hash
               << '\n';
    }
}

std::vector<std::uint64_t> hash_stream(std::string_view scene, std::uint64_t seed, std::uint32_t entities,
                                       std::uint64_t ticks, std::uint32_t threads) {
    strata::sim::SceneRunSpec spec;
    spec.scene = strata::tests::full_catalog().find(scene);
    REQUIRE(spec.scene != nullptr);
    spec.seed = seed;
    spec.entity_count = entities;
    strata::jobs::PoolOptions options;
    options.thread_count = threads;
    options.record_timing = false;
    strata::jobs::ThreadPool pool(options);
    return strata::sim::run_hash_stream(spec, ticks, &pool);
}

constexpr std::string_view scripted_suffix = "_scripted";

std::vector<strata::sim::InputFrame> scripted_arena_frames(std::uint64_t seed, std::uint64_t ticks) {
    const strata::sim::PlayerInputBinding& binding = strata::sim::arena::input_binding;
    std::vector<strata::sim::InputFrame> frames;
    frames.reserve(static_cast<std::size_t>(ticks));
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        std::vector<std::uint64_t> commands;
        for (std::uint32_t player = 0; player < binding.player_count; ++player) {
            commands.push_back(binding.scripted_command(seed, player, tick, strata::sim::InputScript::varied));
        }
        frames.push_back(strata::sim::player_input_frame(binding, tick, commands));
    }
    return frames;
}

std::vector<std::uint64_t> scripted_hash_stream(std::string_view scene, std::uint64_t seed, std::uint32_t entities,
                                                std::uint64_t ticks, std::uint32_t threads) {
    const std::string_view base = scene.substr(0, scene.size() - scripted_suffix.size());
    REQUIRE(base == "arena");
    strata::sim::SceneRunSpec spec;
    spec.scene = strata::tests::full_catalog().find(base);
    REQUIRE(spec.scene != nullptr);
    REQUIRE(spec.scene->player_inputs != nullptr);
    spec.seed = seed;
    spec.entity_count = entities;
    const std::span<const double> parameters = spec.scene->player_inputs->session_parameters;
    spec.parameters.assign(parameters.begin(), parameters.end());
    strata::jobs::PoolOptions options;
    options.thread_count = threads;
    options.record_timing = false;
    strata::jobs::ThreadPool pool(options);
    const std::vector<strata::sim::InputFrame> frames = scripted_arena_frames(seed, ticks);
    return strata::sim::record_scene(spec, ticks, &pool, frames).hashes;
}

StreamSource stream_source_for(std::string_view scene) {
    return scene.ends_with(scripted_suffix) ? &scripted_hash_stream : &hash_stream;
}

const strata::sim::SceneDefinition* definition_for(std::string_view scene) {
    if (scene.ends_with(scripted_suffix)) {
        return strata::tests::full_catalog().find(scene.substr(0, scene.size() - scripted_suffix.size()));
    }
    return strata::tests::full_catalog().find(scene);
}

std::vector<GoldenRow> compute_rows(std::string_view scene, const HorizonSpec& horizon) {
    const strata::sim::SceneDefinition* definition = definition_for(scene);
    REQUIRE(definition != nullptr);
    const StreamSource source = stream_source_for(scene);
    const std::uint32_t entities = horizon.entities != 0 ? horizon.entities : definition->default_entity_count;
    std::uint64_t last_tick = 0;
    for (const std::uint64_t tick : horizon.ticks) {
        last_tick = tick > last_tick ? tick : last_tick;
    }
    std::vector<GoldenRow> rows;
    for (const std::uint64_t seed : horizon.seeds) {
        const std::vector<std::uint64_t> reference = source(scene, seed, entities, last_tick, horizon.threads[0]);
        for (std::size_t index = 1; index < horizon.threads.size(); ++index) {
            INFO("seed " << seed << " threads " << horizon.threads[index]);
            REQUIRE(source(scene, seed, entities, last_tick, horizon.threads[index]) == reference);
        }
        for (const std::uint64_t tick : horizon.ticks) {
            rows.push_back(GoldenRow{seed, entities, tick, reference[tick]});
        }
    }
    return rows;
}

void check_golden(std::string_view scene, const HorizonSpec& horizon) {
    INFO("scene " << scene << " horizon " << horizon.name);
    const char* only = std::getenv("STRATA_GOLDEN_ONLY");
    if (only != nullptr && std::string_view(only) != scene) {
        return;
    }
    const char* update = std::getenv("STRATA_UPDATE_GOLDEN");
    if (update != nullptr && (std::string_view(update) == "1" || std::string_view(update) == scene)) {
        write_golden(scene, horizon.name, compute_rows(scene, horizon));
        return;
    }
    const std::vector<GoldenRow> rows = read_golden(scene, horizon.name);
    std::map<std::tuple<std::uint64_t, std::uint32_t>, std::uint64_t> last_tick;
    for (const GoldenRow& row : rows) {
        std::uint64_t& tick = last_tick[{row.seed, row.entities}];
        tick = row.tick > tick ? row.tick : tick;
    }
    for (const auto& [key, ticks] : last_tick) {
        const auto [seed, entities] = key;
        for (const std::uint32_t threads : horizon.threads) {
            INFO("seed " << seed << " entities " << entities << " threads " << threads);
            const std::vector<std::uint64_t> stream = stream_source_for(scene)(scene, seed, entities, ticks, threads);
            for (const GoldenRow& row : rows) {
                if (row.seed == seed && row.entities == entities) {
                    INFO("tick " << row.tick);
                    CHECK(stream[row.tick] == row.hash);
                }
            }
        }
    }
}

}

TEST_CASE("golden hashes of the short horizon hold at every thread count", "[quick]") {
    check_golden("particles", quick_horizon);
    check_golden("swarm", quick_horizon);
    check_golden("rubble", quick_horizon);
    check_golden("arena", quick_horizon);
    check_golden("arena_scripted", quick_horizon);
    check_golden("swarm-garden", quick_horizon);
    check_golden("rubble-towers", towers_quick_horizon);
    check_golden("echo-arena", quick_horizon);
    check_golden("last-block", block_quick_horizon);
}

TEST_CASE("golden hashes of the long horizon hold at every thread count", "[full]") {
    check_golden("particles", full_horizon);
    check_golden("swarm", full_horizon);
    check_golden("rubble", full_horizon);
    check_golden("arena", full_horizon);
    check_golden("arena_scripted", full_horizon);
    check_golden("swarm-garden", garden_full_horizon);
    check_golden("rubble-towers", full_horizon);
    check_golden("echo-arena", full_horizon);
    check_golden("last-block", full_horizon);
}
