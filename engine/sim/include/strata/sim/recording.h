#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "strata/core/merge_order.h"
#include "strata/sim/input_frame.h"

namespace strata::sim {

inline constexpr std::array<char, 8> recording_magic = {'S', 'T', 'R', 'A', 'T', 'R', 'E', 'C'};
inline constexpr std::uint32_t recording_format_version = 2;
inline constexpr std::uint32_t recording_format_version_without_identity = 1;
inline constexpr std::uint32_t max_recorded_commit_bytes = 64;

struct RecordingIdentity {
    core::MergeOrder merge_order = core::build_merge_order;
    core::ContactOrder contact_order = core::build_contact_order;
    std::string git_commit;

    bool operator==(const RecordingIdentity&) const = default;
};

RecordingIdentity this_build_recording_identity();

struct Recording {
    std::string scene;
    std::uint64_t seed = 0;
    std::uint32_t entity_count = 0;
    std::vector<double> parameters;
    std::vector<InputFrame> frames;
    std::vector<std::uint64_t> hashes;
    std::optional<RecordingIdentity> identity = this_build_recording_identity();

    std::uint64_t tick_count() const noexcept { return frames.size(); }
};

std::vector<std::byte> encode_recording(const Recording& recording);
std::expected<Recording, std::string> decode_recording(std::span<const std::byte> bytes);
std::expected<void, std::string> save_recording(const std::string& path, const Recording& recording);
std::expected<Recording, std::string> load_recording(const std::string& path);
std::expected<void, std::string> check_recording_identity(const Recording& recording);
std::optional<std::string> recording_identity_warning(const Recording& recording);

}
