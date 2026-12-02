#include "strata/sim/scene_run.h"

#include <utility>

#include "strata/core/assertion.h"
#include "strata/jobs/pool_options.h"
#include "strata/sim/fixed_step_loop.h"

namespace strata::sim {
namespace {

std::uint64_t current_hash(const SceneState& state) {
    const std::optional<std::uint64_t> hash = scene_state_hash(state);
    STRATA_ASSERT_MSG(hash.has_value(), "a scene run hashes only after its simulation exists");
    return *hash;
}

std::uint32_t threads_of(const jobs::ThreadPool* pool) noexcept {
    return pool == nullptr ? 1U : pool->thread_count();
}

void step_with_perturbation(const SceneDefinition& scene, SceneState& state, const TickPerturbation& perturbation) {
    if (perturbation.hook != nullptr) {
        perturbation.hook(perturbation.user, *state.simulation, state.tick, state.threads);
    }
    static_cast<void>(step_scene_tick(scene, state));
}

void queue_scripted_edits(SceneState& state, std::span<const InputFrame> scripted_inputs) {
    for (const InputFrame& frame : scripted_inputs) {
        if (frame.tick != state.tick) {
            continue;
        }
        for (const ComponentEdit& edit : frame.edits) {
            queue_component_edit(state, edit);
        }
    }
}

}

SceneState make_scene_state(const SceneRunSpec& spec, jobs::ThreadPool* pool) {
    STRATA_ASSERT_MSG(spec.scene != nullptr, "a scene run needs a scene");
    SceneState state;
    state.seed = spec.seed;
    state.threads = threads_of(pool);
    state.pool = pool;
    state.entity_count = spec.entity_count;
    state.parameters = spec.parameters;
    ensure_simulation(*spec.scene, state);
    return state;
}

std::vector<std::uint64_t> run_hash_stream(const SceneRunSpec& spec, std::uint64_t ticks, jobs::ThreadPool* pool,
                                           const TickPerturbation& perturbation) {
    SceneState state = make_scene_state(spec, pool);
    std::vector<std::uint64_t> hashes;
    hashes.reserve(static_cast<std::size_t>(ticks) + 1);
    hashes.push_back(current_hash(state));
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        step_with_perturbation(*spec.scene, state, perturbation);
        hashes.push_back(current_hash(state));
    }
    return hashes;
}

StreamComparison run_and_compare(const SceneRunSpec& spec, std::span<const std::uint64_t> expected,
                                 jobs::ThreadPool* pool, const TickPerturbation& perturbation) {
    STRATA_ASSERT_MSG(!expected.empty(), "a hash stream holds at least the hash at tick 0");
    StreamComparison result;
    SceneState state = make_scene_state(spec, pool);
    result.final_hash = current_hash(state);
    if (result.final_hash != expected[0]) {
        result.divergence = Divergence{0, expected[0], result.final_hash};
        return result;
    }
    for (std::size_t tick = 1; tick < expected.size(); ++tick) {
        step_with_perturbation(*spec.scene, state, perturbation);
        result.final_hash = current_hash(state);
        result.ticks_compared = tick;
        if (result.final_hash != expected[tick]) {
            result.divergence = Divergence{tick, expected[tick], result.final_hash};
            return result;
        }
    }
    return result;
}

Recording begin_recording(const SceneDefinition& scene, SceneState& state) {
    STRATA_ASSERT_MSG(state.tick == 0, "a recording starts at tick 0");
    ensure_simulation(scene, state);
    Recording recording;
    recording.scene = std::string(scene.name);
    recording.seed = state.simulation->config().seed;
    recording.entity_count = state.simulation->config().entity_count;
    recording.parameters = state.simulation->config().parameters;
    recording.hashes.push_back(current_hash(state));
    return recording;
}

void record_tick(const SceneDefinition& scene, SceneState& state, Recording& recording) {
    STRATA_ASSERT_MSG(recording.frames.size() == state.tick, "record_tick must follow every tick of the run");
    recording.frames.push_back(step_scene_tick(scene, state));
    recording.hashes.push_back(current_hash(state));
}

Recording record_scene(const SceneRunSpec& spec, std::uint64_t ticks, jobs::ThreadPool* pool,
                       std::span<const InputFrame> scripted_inputs) {
    SceneState state = make_scene_state(spec, pool);
    Recording recording = begin_recording(*spec.scene, state);
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        queue_scripted_edits(state, scripted_inputs);
        record_tick(*spec.scene, state, recording);
    }
    return recording;
}

std::expected<SceneRunSpec, std::string> replay_spec(const SceneCatalog& catalog, const Recording& recording) {
    const SceneDefinition* scene = catalog.find(recording.scene);
    if (scene == nullptr) {
        return std::unexpected("recording names unknown scene '" + recording.scene + "'");
    }
    if (recording.hashes.size() != recording.frames.size() + 1) {
        return std::unexpected("recording hash stream does not match its tick count");
    }
    if (auto identity = check_recording_identity(recording); !identity) {
        return std::unexpected(identity.error());
    }
    if (auto parameters = check_scene_parameters(*scene, recording.parameters); !parameters) {
        return std::unexpected(parameters.error());
    }
    SceneRunSpec spec;
    spec.scene = scene;
    spec.seed = recording.seed;
    spec.entity_count = recording.entity_count;
    spec.parameters = recording.parameters;
    return spec;
}

std::expected<void, std::string> check_recorded_edits(const SceneSimulation& simulation, const Recording& recording) {
    for (std::size_t frame = 0; frame < recording.frames.size(); ++frame) {
        const std::vector<ComponentEdit>& edits = recording.frames[frame].edits;
        for (std::size_t index = 0; index < edits.size(); ++index) {
            if (auto valid = simulation.check_edit_target(edits[index]); !valid) {
                return std::unexpected("frame " + std::to_string(frame) + " edit " + std::to_string(index) + ": " +
                                       valid.error());
            }
        }
    }
    return {};
}

std::expected<StreamComparison, std::string> replay_recording(const SceneCatalog& catalog, const Recording& recording,
                                                              jobs::ThreadPool* pool, const TickPerturbation& perturbation) {
    auto spec = replay_spec(catalog, recording);
    if (!spec) {
        return std::unexpected(spec.error());
    }
    StreamComparison result;
    SceneState state = make_scene_state(*spec, pool);
    if (auto edits = check_recorded_edits(*state.simulation, recording); !edits) {
        return std::unexpected(edits.error());
    }
    result.final_hash = current_hash(state);
    if (result.final_hash != recording.hashes[0]) {
        result.divergence = Divergence{0, recording.hashes[0], result.final_hash};
        return result;
    }
    for (std::size_t index = 0; index < recording.frames.size(); ++index) {
        state.pending_input = recording.frames[index];
        step_with_perturbation(*spec->scene, state, perturbation);
        result.final_hash = current_hash(state);
        result.ticks_compared = index + 1;
        if (result.final_hash != recording.hashes[index + 1]) {
            result.divergence = Divergence{index + 1, recording.hashes[index + 1], result.final_hash};
            return result;
        }
    }
    return result;
}

DeterminismVerifier::DeterminismVerifier(std::vector<std::uint32_t> thread_counts,
                                         const TickPerturbation& perturbation)
    : thread_counts_(std::move(thread_counts)), pools_(thread_counts_.size()), perturbation_(perturbation) {
    STRATA_ASSERT_MSG(!thread_counts_.empty(), "verification needs at least one thread count");
}

jobs::ThreadPool* DeterminismVerifier::pool_for(std::size_t index) {
    if (!pools_[index]) {
        jobs::PoolOptions options;
        options.thread_count = thread_counts_[index];
        options.record_timing = false;
        pools_[index] = std::make_unique<jobs::ThreadPool>(options);
    }
    return pools_[index].get();
}

DeterminismVerifier::SeedResult DeterminismVerifier::verify_seed(SceneRunSpec spec, std::uint64_t ticks) {
    SeedResult result;
    result.seed = spec.seed;
    const std::vector<std::uint64_t> reference = run_hash_stream(spec, ticks, pool_for(0), perturbation_);
    result.final_hash = reference.back();
    for (std::size_t index = 1; index < thread_counts_.size(); ++index) {
        const StreamComparison comparison = run_and_compare(spec, reference, pool_for(index), perturbation_);
        if (comparison.divergence) {
            result.diverging_threads = thread_counts_[index];
            result.divergence = comparison.divergence;
            return result;
        }
    }
    return result;
}

}
