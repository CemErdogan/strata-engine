#include <catch2/catch_test_macros.hpp>

#include <unistd.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "strata/core/build_info.h"
#include "strata/core/hash64.h"
#include "strata/core/merge_order.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/thread_pool.h"
#include "strata/sim/physics_components.h"
#include "strata/sim/recording.h"
#include "scene_catalog_fixture.h"
#include "strata/sim/scene_run.h"

namespace {

using strata::sim::ComponentEdit;
using strata::sim::InputFrame;
using strata::sim::Recording;
using strata::sim::SceneRunSpec;

constexpr std::uint32_t tested_thread_counts[] = {1, 2, 8, 14};

strata::jobs::ThreadPool make_pool(std::uint32_t threads) {
    strata::jobs::PoolOptions options;
    options.thread_count = threads;
    options.record_timing = false;
    return strata::jobs::ThreadPool(options);
}

SceneRunSpec spec_for(std::string_view scene, std::uint64_t seed, std::uint32_t entities) {
    SceneRunSpec spec;
    spec.scene = strata::tests::builtin_catalog().find(scene);
    REQUIRE(spec.scene != nullptr);
    spec.seed = seed;
    spec.entity_count = entities;
    return spec;
}

strata::ecs::ComponentId component_named(const SceneRunSpec& spec, std::string_view name) {
    const strata::sim::SceneState state = strata::sim::make_scene_state(spec, nullptr);
    for (const strata::ecs::ComponentReflection& reflection : state.simulation->reflection().all()) {
        if (reflection.name == name) {
            return reflection.component;
        }
    }
    FAIL("component " << name << " is not reflected");
    return strata::ecs::invalid_type_id;
}

ComponentEdit float_edit(strata::ecs::ComponentId component, std::uint32_t entity, std::uint32_t offset, float value) {
    return ComponentEdit{strata::ecs::Entity{entity, 0}, component, offset, strata::ecs::FieldType::f32,
                         std::bit_cast<std::uint32_t>(value)};
}

std::vector<InputFrame> inspector_script(const SceneRunSpec& spec) {
    const strata::ecs::ComponentId position = component_named(spec, "Position");
    const strata::ecs::ComponentId velocity = component_named(spec, "Velocity");
    std::vector<InputFrame> script(3);
    script[0].tick = 5;
    script[0].edits.push_back(float_edit(position, 7, 0, 100.0F));
    script[1].tick = 9;
    script[1].edits.push_back(float_edit(velocity, 11, 4, -30.0F));
    script[1].edits.push_back(float_edit(position, 11, 4, 250.0F));
    script[2].tick = 14;
    script[2].edits.push_back(float_edit(position, 900000, 0, 1.0F));
    return script;
}

Recording sample_recording() {
    Recording recording;
    recording.scene = "swarm";
    recording.seed = 0x0123456789abcdefULL;
    recording.entity_count = 4242;
    recording.parameters = {0.08, -0.0, 1e300};
    recording.hashes = {11, 22, 33, 44};
    recording.frames.resize(3);
    for (std::uint64_t tick = 0; tick < 3; ++tick) {
        recording.frames[tick].tick = tick;
    }
    recording.frames[1].edits.push_back(
        ComponentEdit{strata::ecs::Entity{3, 9}, 2, 4, strata::ecs::FieldType::u64, 0xfedcba9876543210ULL});
    recording.frames[1].edits.push_back(
        ComponentEdit{strata::ecs::Entity{0xffffffffU, 1}, 0, 0, strata::ecs::FieldType::u8, 7});
    return recording;
}

void check_same_recording(const Recording& left, const Recording& right) {
    CHECK(left.scene == right.scene);
    CHECK(left.seed == right.seed);
    CHECK(left.entity_count == right.entity_count);
    REQUIRE(left.parameters.size() == right.parameters.size());
    for (std::size_t index = 0; index < left.parameters.size(); ++index) {
        CHECK(std::bit_cast<std::uint64_t>(left.parameters[index]) ==
              std::bit_cast<std::uint64_t>(right.parameters[index]));
    }
    CHECK(left.hashes == right.hashes);
    CHECK(left.identity == right.identity);
    REQUIRE(left.frames.size() == right.frames.size());
    for (std::size_t index = 0; index < left.frames.size(); ++index) {
        CHECK(left.frames[index].tick == right.frames[index].tick);
        CHECK(left.frames[index].edits == right.frames[index].edits);
    }
}

void reseal(std::vector<std::byte>& bytes) {
    const std::size_t body = bytes.size() - 8;
    const std::uint64_t checksum = strata::core::hash_bytes(std::span<const std::byte>(bytes.data(), body));
    for (std::size_t index = 0; index < 8; ++index) {
        bytes[body + index] = static_cast<std::byte>((checksum >> (8 * index)) & 0xffU);
    }
}

std::size_t identity_bytes(const Recording& recording) {
    return recording.identity ? 1 + 1 + 4 + recording.identity->git_commit.size() : 0;
}

std::size_t first_frame_offset(const Recording& recording) {
    return 8 + 4 + identity_bytes(recording) + 4 + recording.scene.size() + 8 + 4 + 4 + 8 * recording.parameters.size() + 8 + 8;
}

strata::ecs::Entity dynamic_body_entity(const SceneRunSpec& spec) {
    const strata::sim::SceneState state = strata::sim::make_scene_state(spec, nullptr);
    const strata::ecs::World& world = state.simulation->world();
    for (std::uint32_t index = 0; index < spec.entity_count + 64; ++index) {
        const strata::ecs::Entity entity{index, 0};
        if (!world.alive(entity)) {
            continue;
        }
        const auto* body = world.get<strata::sim::physics::Body>(entity);
        if (body != nullptr && body->inverse_mass > 0.0F) {
            return entity;
        }
    }
    FAIL("no dynamic body in the scene");
    return strata::ecs::Entity{};
}

std::string forged_replay_error(Recording recording, const ComponentEdit& edit) {
    recording.frames[1].edits = {edit};
    const auto decoded = strata::sim::decode_recording(strata::sim::encode_recording(recording));
    REQUIRE(decoded.has_value());
    const auto replayed = strata::sim::replay_recording(strata::tests::builtin_catalog(), *decoded, nullptr);
    REQUIRE_FALSE(replayed.has_value());
    return replayed.error();
}

std::string forged_parameter_error(Recording recording, std::vector<double> parameters) {
    recording.parameters = std::move(parameters);
    const auto decoded = strata::sim::decode_recording(strata::sim::encode_recording(recording));
    REQUIRE(decoded.has_value());
    const auto spec = strata::sim::replay_spec(strata::tests::builtin_catalog(), *decoded);
    REQUIRE_FALSE(spec.has_value());
    return spec.error();
}

std::string decode_error(const std::vector<std::byte>& bytes) {
    const auto decoded = strata::sim::decode_recording(bytes);
    REQUIRE_FALSE(decoded.has_value());
    return decoded.error();
}

}

TEST_CASE("a recording survives an encode and decode round trip and a file round trip") {
    const Recording original = sample_recording();
    const std::vector<std::byte> bytes = strata::sim::encode_recording(original);
    CHECK(static_cast<char>(bytes[0]) == 'S');
    CHECK(static_cast<std::uint8_t>(bytes[8]) == strata::sim::recording_format_version);
    CHECK(static_cast<std::uint8_t>(bytes[9]) == 0);
    const auto decoded = strata::sim::decode_recording(bytes);
    REQUIRE(decoded.has_value());
    check_same_recording(original, *decoded);
    CHECK(strata::sim::encode_recording(*decoded) == bytes);

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / ("strata_recording_" + std::to_string(::getpid()) + ".rec");
    REQUIRE(strata::sim::save_recording(path.string(), original).has_value());
    const auto loaded = strata::sim::load_recording(path.string());
    REQUIRE(loaded.has_value());
    check_same_recording(original, *loaded);
    CHECK(std::filesystem::file_size(path) == bytes.size());
    std::filesystem::remove(path);
}

TEST_CASE("a recording stores the merge order, the contact order and the git commit of the writing build") {
    const SceneRunSpec spec = spec_for("swarm", 2, 300);
    const Recording recording = strata::sim::record_scene(spec, 4, nullptr);
    REQUIRE(recording.identity.has_value());
    CHECK(recording.identity->merge_order == strata::core::build_merge_order);
    CHECK(recording.identity->contact_order == strata::core::build_contact_order);
    CHECK(recording.identity->git_commit == std::string(strata::core::build_info().git_commit));
    const std::vector<std::byte> bytes = strata::sim::encode_recording(recording);
    CHECK(static_cast<std::uint8_t>(bytes[8]) == 2);
    const auto decoded = strata::sim::decode_recording(bytes);
    REQUIRE(decoded.has_value());
    CHECK(decoded->identity == recording.identity);
    CHECK(strata::sim::check_recording_identity(*decoded).has_value());
    CHECK_FALSE(strata::sim::recording_identity_warning(*decoded).has_value());
}

TEST_CASE("replay refuses a recording written with another merge or contact order and names both values") {
    const SceneRunSpec spec = spec_for("rubble", 1, 400);
    const Recording original = strata::sim::record_scene(spec, 6, nullptr);
    const auto other_merge = original.identity->merge_order == strata::core::MergeOrder::canonical
                                 ? strata::core::MergeOrder::completion
                                 : strata::core::MergeOrder::canonical;
    const auto other_contact = original.identity->contact_order == strata::core::ContactOrder::cell
                                   ? strata::core::ContactOrder::pair
                                   : strata::core::ContactOrder::cell;
    const std::string this_merge = strata::core::merge_order_name(strata::core::build_merge_order);
    const std::string this_contact = strata::core::contact_order_name(strata::core::build_contact_order);

    Recording merge_forgery = original;
    merge_forgery.identity->merge_order = other_merge;
    const auto merge_decoded = strata::sim::decode_recording(strata::sim::encode_recording(merge_forgery));
    REQUIRE(merge_decoded.has_value());
    const auto merge_replay = strata::sim::replay_recording(strata::tests::builtin_catalog(), *merge_decoded, nullptr);
    REQUIRE_FALSE(merge_replay.has_value());
    CHECK(merge_replay.error().find(std::string("merge order '") + strata::core::merge_order_name(other_merge) + "'") !=
          std::string::npos);
    CHECK(merge_replay.error().find("merge order '" + this_merge + "'") != std::string::npos);

    Recording contact_forgery = original;
    contact_forgery.identity->contact_order = other_contact;
    const auto contact_decoded = strata::sim::decode_recording(strata::sim::encode_recording(contact_forgery));
    REQUIRE(contact_decoded.has_value());
    const auto contact_spec = strata::sim::replay_spec(strata::tests::builtin_catalog(), *contact_decoded);
    REQUIRE_FALSE(contact_spec.has_value());
    CHECK(contact_spec.error().find(std::string("contact order '") + strata::core::contact_order_name(other_contact) +
                                    "'") != std::string::npos);
    CHECK(contact_spec.error().find("contact order '" + this_contact + "'") != std::string::npos);
}

TEST_CASE("a recording from another commit with equal flags replays with a warning") {
    const SceneRunSpec spec = spec_for("swarm", 4, 300);
    Recording recording = strata::sim::record_scene(spec, 6, nullptr);
    recording.identity->git_commit = "0000000000000000000000000000000000000000";
    const auto decoded = strata::sim::decode_recording(strata::sim::encode_recording(recording));
    REQUIRE(decoded.has_value());
    const auto warning = strata::sim::recording_identity_warning(*decoded);
    REQUIRE(warning.has_value());
    CHECK(warning->find("0000000000000000000000000000000000000000") != std::string::npos);
    CHECK(warning->find(std::string(strata::core::build_info().git_commit)) != std::string::npos);
    const auto replayed = strata::sim::replay_recording(strata::tests::builtin_catalog(), *decoded, nullptr);
    REQUIRE(replayed.has_value());
    CHECK_FALSE(replayed->divergence.has_value());
    CHECK(replayed->ticks_compared == 6);
}

TEST_CASE("a version 1 recording without a build identity is still read and replayed with a warning") {
    const SceneRunSpec spec = spec_for("swarm", 6, 300);
    Recording recording = strata::sim::record_scene(spec, 6, nullptr);
    recording.identity.reset();
    const std::vector<std::byte> bytes = strata::sim::encode_recording(recording);
    CHECK(static_cast<std::uint8_t>(bytes[8]) == strata::sim::recording_format_version_without_identity);
    const auto decoded = strata::sim::decode_recording(bytes);
    REQUIRE(decoded.has_value());
    CHECK_FALSE(decoded->identity.has_value());
    CHECK(strata::sim::encode_recording(*decoded) == bytes);
    const auto warning = strata::sim::recording_identity_warning(*decoded);
    REQUIRE(warning.has_value());
    CHECK(warning->find("no build identity") != std::string::npos);
    const auto replayed = strata::sim::replay_recording(strata::tests::builtin_catalog(), *decoded, nullptr);
    REQUIRE(replayed.has_value());
    CHECK_FALSE(replayed->divergence.has_value());
}

TEST_CASE("the decoder rejects damaged recordings with a reason") {
    const Recording original = sample_recording();
    const std::vector<std::byte> bytes = strata::sim::encode_recording(original);

    for (std::size_t length = 0; length < bytes.size(); length += 7) {
        INFO("length " << length);
        CHECK_FALSE(strata::sim::decode_recording(std::span<const std::byte>(bytes.data(), length)).has_value());
    }

    std::vector<std::byte> bad_magic = bytes;
    bad_magic[0] = std::byte{'X'};
    CHECK(decode_error(bad_magic).find("magic") != std::string::npos);

    std::vector<std::byte> bad_version = bytes;
    bad_version[8] = std::byte{99};
    CHECK(decode_error(bad_version).find("version 99") != std::string::npos);

    std::vector<std::byte> bad_merge_order = bytes;
    bad_merge_order[12] = std::byte{7};
    reseal(bad_merge_order);
    CHECK(decode_error(bad_merge_order).find("unknown merge order 7") != std::string::npos);

    std::vector<std::byte> bad_contact_order = bytes;
    bad_contact_order[13] = std::byte{7};
    reseal(bad_contact_order);
    CHECK(decode_error(bad_contact_order).find("unknown contact order 7") != std::string::npos);

    std::vector<std::byte> flipped = bytes;
    flipped[bytes.size() - 20] ^= std::byte{0x01};
    CHECK(decode_error(flipped).find("checksum") != std::string::npos);

    const std::size_t frame_one = first_frame_offset(original) + 8 + 4 + 8;
    std::vector<std::byte> bad_type = bytes;
    bad_type[frame_one + 8 + 4 + 16] = std::byte{9};
    reseal(bad_type);
    CHECK(decode_error(bad_type).find("field type") != std::string::npos);

    std::vector<std::byte> mislabelled = bytes;
    mislabelled[frame_one] = std::byte{5};
    reseal(mislabelled);
    CHECK(decode_error(mislabelled).find("labelled tick 5") != std::string::npos);

    std::vector<std::byte> huge_count = bytes;
    huge_count[first_frame_offset(original) - 8 + 7] = std::byte{0x7f};
    reseal(huge_count);
    CHECK(decode_error(huge_count).find("more ticks") != std::string::npos);

    std::vector<std::byte> trailing = bytes;
    trailing.insert(trailing.end() - 8, std::byte{0});
    reseal(trailing);
    CHECK(decode_error(trailing).find("trailing") != std::string::npos);
}

TEST_CASE("a changed input is detected at the first tick whose state it changes") {
    const SceneRunSpec spec = spec_for("swarm", 5, 1500);
    const std::vector<InputFrame> script = inspector_script(spec);
    const Recording recording = strata::sim::record_scene(spec, 20, nullptr, script);
    REQUIRE(recording.frames[9].edits.size() == 2);

    Recording changed_value = recording;
    changed_value.frames[9].edits[0].bits = std::bit_cast<std::uint32_t>(-31.0F);
    const auto first = strata::sim::replay_recording(strata::tests::builtin_catalog(), changed_value, nullptr);
    REQUIRE(first.has_value());
    REQUIRE(first->divergence.has_value());
    CHECK(first->divergence->tick == 10);
    CHECK(first->divergence->expected == recording.hashes[10]);
    CHECK(first->ticks_compared == 10);

    Recording injected = strata::sim::decode_recording(strata::sim::encode_recording(recording)).value();
    injected.frames[3].edits.push_back(script[0].edits[0]);
    const auto second = strata::sim::replay_recording(strata::tests::builtin_catalog(),
        strata::sim::decode_recording(strata::sim::encode_recording(injected)).value(), nullptr);
    REQUIRE(second.has_value());
    REQUIRE(second->divergence.has_value());
    CHECK(second->divergence->tick == 4);

    Recording other_seed = recording;
    other_seed.seed = 6;
    const auto third = strata::sim::replay_recording(strata::tests::builtin_catalog(), other_seed, nullptr);
    REQUIRE(third.has_value());
    REQUIRE(third->divergence.has_value());
    CHECK(third->divergence->tick == 0);

    Recording unknown = recording;
    unknown.scene = "nosuchscene";
    CHECK_FALSE(strata::sim::replay_recording(strata::tests::builtin_catalog(), unknown, nullptr).has_value());
}

TEST_CASE("the recorded frames carry the inspector edits and the edits change the state") {
    const SceneRunSpec spec = spec_for("swarm", 5, 1500);
    const Recording with_edits = strata::sim::record_scene(spec, 20, nullptr, inspector_script(spec));
    const Recording without_edits = strata::sim::record_scene(spec, 20, nullptr);
    CHECK(with_edits.frames[5].edits.size() == 1);
    CHECK(with_edits.frames[14].edits.size() == 1);
    CHECK(with_edits.frames[6].edits.empty());
    CHECK(with_edits.hashes.size() == 21);
    for (std::size_t tick = 0; tick <= 5; ++tick) {
        CHECK(with_edits.hashes[tick] == without_edits.hashes[tick]);
    }
    CHECK(with_edits.hashes[6] != without_edits.hashes[6]);
}

TEST_CASE("record then replay gives the same hash stream at every thread count", "[cross_thread]") {
    for (const auto& [scene, entities] : {std::pair<std::string_view, std::uint32_t>{"swarm", 2500},
                                          std::pair<std::string_view, std::uint32_t>{"particles", 3000}}) {
        INFO("scene " << scene);
        strata::jobs::ThreadPool recording_pool = make_pool(4);
        const Recording recording = strata::sim::record_scene(spec_for(scene, 2, entities), 40, &recording_pool);
        const Recording decoded = strata::sim::decode_recording(strata::sim::encode_recording(recording)).value();
        for (const std::uint32_t threads : tested_thread_counts) {
            INFO("threads " << threads);
            strata::jobs::ThreadPool pool = make_pool(threads);
            const auto replayed = strata::sim::replay_recording(strata::tests::builtin_catalog(), decoded, &pool);
            REQUIRE(replayed.has_value());
            CHECK_FALSE(replayed->divergence.has_value());
            CHECK(replayed->ticks_compared == 40);
            CHECK(replayed->final_hash == recording.hashes.back());
        }
    }
}

TEST_CASE("a recording with inspector edits replays identically at every thread count", "[cross_thread]") {
    for (const std::string_view scene : {"swarm", "particles"}) {
        INFO("scene " << scene);
        const SceneRunSpec spec = spec_for(scene, 8, 2500);
        strata::jobs::ThreadPool recording_pool = make_pool(2);
        const Recording recording = strata::sim::record_scene(spec, 24, &recording_pool, inspector_script(spec));
        const Recording decoded = strata::sim::decode_recording(strata::sim::encode_recording(recording)).value();
        for (const std::uint32_t threads : tested_thread_counts) {
            INFO("threads " << threads);
            strata::jobs::ThreadPool pool = make_pool(threads);
            const auto replayed = strata::sim::replay_recording(strata::tests::builtin_catalog(), decoded, &pool);
            REQUIRE(replayed.has_value());
            CHECK_FALSE(replayed->divergence.has_value());
            CHECK(replayed->final_hash == recording.hashes.back());
        }
    }
}

TEST_CASE("replay refuses a forged recording whose edit targets a field the scene does not declare") {
    const SceneRunSpec spec = spec_for("rubble", 3, 400);
    const Recording recording = strata::sim::record_scene(spec, 4, nullptr);
    const strata::ecs::Entity body_entity = dynamic_body_entity(spec);
    const strata::ecs::ComponentId body = component_named(spec, "Body");
    const ComponentEdit oversized{body_entity, body,
                                  static_cast<std::uint32_t>(offsetof(strata::sim::physics::Body, half_x)),
                                  strata::ecs::FieldType::f32, std::bit_cast<std::uint32_t>(50.0F)};
    const std::string error = forged_replay_error(recording, oversized);
    CHECK(error.find("frame 1") != std::string::npos);
    CHECK(error.find("'Body'") != std::string::npos);
    CHECK(error.find("offset 4") != std::string::npos);

    const ComponentEdit unknown_component{body_entity, 999, 0, strata::ecs::FieldType::f32, 0};
    CHECK(forged_replay_error(recording, unknown_component).find("component 999") != std::string::npos);

    const ComponentEdit wrong_type{body_entity, body,
                                   static_cast<std::uint32_t>(offsetof(strata::sim::physics::Body, friction)),
                                   strata::ecs::FieldType::u32, 1};
    CHECK(forged_replay_error(recording, wrong_type).find("'Body'") != std::string::npos);

    strata::sim::SceneState state = strata::sim::make_scene_state(spec, nullptr);
    InputFrame frame;
    frame.edits = {oversized};
    CHECK(state.simulation->apply_input(frame) == 0);
    CHECK(state.simulation->world().get<strata::sim::physics::Body>(body_entity)->half_x < 50.0F);
}

TEST_CASE("replay refuses a forged recording whose edit carries a non-finite or oversized value") {
    const SceneRunSpec spec = spec_for("swarm", 3, 300);
    const Recording recording = strata::sim::record_scene(spec, 4, nullptr);
    const strata::ecs::ComponentId position = component_named(spec, "Position");
    const ComponentEdit not_a_number{strata::ecs::Entity{2, 0}, position, 0, strata::ecs::FieldType::f32,
                                     std::bit_cast<std::uint32_t>(std::numeric_limits<float>::quiet_NaN())};
    CHECK(forged_replay_error(recording, not_a_number).find("not finite") != std::string::npos);
    const ComponentEdit infinite{strata::ecs::Entity{2, 0}, position, 4, strata::ecs::FieldType::f32,
                                 std::bit_cast<std::uint32_t>(std::numeric_limits<float>::infinity())};
    CHECK(forged_replay_error(recording, infinite).find("not finite") != std::string::npos);
    ComponentEdit wide = float_edit(position, 2, 0, 1.0F);
    wide.bits |= 0x100000000ULL;
    CHECK(forged_replay_error(recording, wide).find("does not fit") != std::string::npos);

    strata::sim::SceneState state = strata::sim::make_scene_state(spec, nullptr);
    InputFrame frame;
    frame.edits = {not_a_number, infinite, wide};
    CHECK(state.simulation->apply_input(frame) == 0);
}

TEST_CASE("replay refuses forged scene parameters outside the declared table") {
    const SceneRunSpec spec = spec_for("swarm", 3, 300);
    const Recording recording = strata::sim::record_scene(spec, 2, nullptr);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double infinity = std::numeric_limits<double>::infinity();
    CHECK(forged_parameter_error(recording, {nan}).find("'cohesion'") != std::string::npos);
    CHECK(forged_parameter_error(recording, {nan}).find("not finite") != std::string::npos);
    CHECK(forged_parameter_error(recording, {0.08, -infinity}).find("'alignment'") != std::string::npos);
    CHECK(forged_parameter_error(recording, {0.08, 0.6, 20.0, 50.0}).find("'separation_radius'") !=
          std::string::npos);
    CHECK(forged_parameter_error(recording, {0.08, 0.6, 20.0, 10.0, 40.0, 1.0}).find("6 parameters") !=
          std::string::npos);

    const SceneRunSpec particles = spec_for("particles", 3, 300);
    const Recording particle_recording = strata::sim::record_scene(particles, 2, nullptr);
    CHECK(forged_parameter_error(particle_recording, {520.0, 0.55, 8.5}).find("whole number") != std::string::npos);

    Recording valid = recording;
    valid.parameters = {0.08, 0.6};
    const auto decoded = strata::sim::decode_recording(strata::sim::encode_recording(valid));
    REQUIRE(decoded.has_value());
    CHECK(strata::sim::replay_spec(strata::tests::builtin_catalog(), *decoded).has_value());
}
