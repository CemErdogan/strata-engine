#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "strata/jobs/thread_pool.h"
#include "strata/sim/recording.h"
#include "strata/sim/scene.h"
#include "strata/sim/scene_catalog.h"

namespace strata::sim {

struct SceneRunSpec {
    const SceneDefinition* scene = nullptr;
    std::uint64_t seed = 0;
    std::uint32_t entity_count = 0;
    std::vector<double> parameters;
};

using TickHook = void (*)(void* user, SceneSimulation& simulation, std::uint64_t tick, std::uint32_t threads);

struct TickPerturbation {
    TickHook hook = nullptr;
    void* user = nullptr;
};

struct Divergence {
    std::uint64_t tick = 0;
    std::uint64_t expected = 0;
    std::uint64_t actual = 0;
};

SceneState make_scene_state(const SceneRunSpec& spec, jobs::ThreadPool* pool);

std::vector<std::uint64_t> run_hash_stream(const SceneRunSpec& spec, std::uint64_t ticks, jobs::ThreadPool* pool,
                                           const TickPerturbation& perturbation = {});

struct StreamComparison {
    std::uint64_t ticks_compared = 0;
    std::uint64_t final_hash = 0;
    std::optional<Divergence> divergence;
};

StreamComparison run_and_compare(const SceneRunSpec& spec, std::span<const std::uint64_t> expected,
                                 jobs::ThreadPool* pool, const TickPerturbation& perturbation = {});

Recording begin_recording(const SceneDefinition& scene, SceneState& state);
void record_tick(const SceneDefinition& scene, SceneState& state, Recording& recording);
Recording record_scene(const SceneRunSpec& spec, std::uint64_t ticks, jobs::ThreadPool* pool,
                       std::span<const InputFrame> scripted_inputs = {});

std::expected<SceneRunSpec, std::string> replay_spec(const SceneCatalog& catalog, const Recording& recording);
std::expected<void, std::string> check_recorded_edits(const SceneSimulation& simulation, const Recording& recording);
std::expected<StreamComparison, std::string> replay_recording(const SceneCatalog& catalog, const Recording& recording,
                                                              jobs::ThreadPool* pool, const TickPerturbation& perturbation = {});

class DeterminismVerifier {
public:
    struct SeedResult {
        std::uint64_t seed = 0;
        std::uint64_t final_hash = 0;
        std::uint32_t diverging_threads = 0;
        std::optional<Divergence> divergence;
    };

    DeterminismVerifier(std::vector<std::uint32_t> thread_counts, const TickPerturbation& perturbation = {});

    SeedResult verify_seed(SceneRunSpec spec, std::uint64_t ticks);
    const std::vector<std::uint32_t>& thread_counts() const noexcept { return thread_counts_; }

private:
    jobs::ThreadPool* pool_for(std::size_t index);

    std::vector<std::uint32_t> thread_counts_;
    std::vector<std::unique_ptr<jobs::ThreadPool>> pools_;
    TickPerturbation perturbation_;
};

}
