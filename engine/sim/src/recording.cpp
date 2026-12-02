#include "strata/sim/recording.h"

#include <bit>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>
#include <utility>

#include "strata/core/build_info.h"
#include "strata/core/hash64.h"

namespace strata::sim {
namespace {

constexpr std::size_t edit_record_bytes = 4 + 4 + 4 + 4 + 1 + 8;
constexpr std::size_t frame_header_bytes = 8 + 4;
constexpr std::size_t checksum_bytes = 8;
constexpr std::uint32_t max_scene_name_bytes = 256;
constexpr std::uint8_t max_field_type = static_cast<std::uint8_t>(ecs::FieldType::i32);
constexpr std::uint8_t max_merge_order = static_cast<std::uint8_t>(core::MergeOrder::completion);
constexpr std::uint8_t max_contact_order = static_cast<std::uint8_t>(core::ContactOrder::cell);

class ByteWriter {
public:
    void put_u8(std::uint8_t value) { bytes_.push_back(static_cast<std::byte>(value)); }

    void put_u32(std::uint32_t value) {
        for (unsigned shift = 0; shift < 32; shift += 8) {
            put_u8(static_cast<std::uint8_t>((value >> shift) & 0xffU));
        }
    }

    void put_u64(std::uint64_t value) {
        for (unsigned shift = 0; shift < 64; shift += 8) {
            put_u8(static_cast<std::uint8_t>((value >> shift) & 0xffU));
        }
    }

    void put_text(const std::string& text) {
        put_u32(static_cast<std::uint32_t>(text.size()));
        for (const char character : text) {
            put_u8(static_cast<std::uint8_t>(character));
        }
    }

    std::vector<std::byte>& bytes() noexcept { return bytes_; }

private:
    std::vector<std::byte> bytes_;
};

class ByteReader {
public:
    explicit ByteReader(std::span<const std::byte> bytes) : bytes_(bytes) {}

    std::size_t remaining() const noexcept { return bytes_.size() - position_; }
    std::size_t position() const noexcept { return position_; }

    bool get_u8(std::uint8_t& out) {
        if (remaining() < 1) {
            return false;
        }
        out = static_cast<std::uint8_t>(bytes_[position_++]);
        return true;
    }

    bool get_u32(std::uint32_t& out) {
        if (remaining() < 4) {
            return false;
        }
        out = 0;
        for (unsigned shift = 0; shift < 32; shift += 8) {
            out |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes_[position_++])) << shift;
        }
        return true;
    }

    bool get_u64(std::uint64_t& out) {
        if (remaining() < 8) {
            return false;
        }
        out = 0;
        for (unsigned shift = 0; shift < 64; shift += 8) {
            out |= static_cast<std::uint64_t>(static_cast<std::uint8_t>(bytes_[position_++])) << shift;
        }
        return true;
    }

    bool get_text(std::string& out, std::uint32_t max_bytes) {
        std::uint32_t size = 0;
        if (!get_u32(size) || size > max_bytes || remaining() < size) {
            return false;
        }
        out.clear();
        out.reserve(size);
        for (std::uint32_t index = 0; index < size; ++index) {
            out.push_back(static_cast<char>(static_cast<std::uint8_t>(bytes_[position_++])));
        }
        return true;
    }

private:
    std::span<const std::byte> bytes_;
    std::size_t position_ = 0;
};

void encode_edit(ByteWriter& writer, const ComponentEdit& edit) {
    writer.put_u32(edit.entity.index);
    writer.put_u32(edit.entity.generation);
    writer.put_u32(edit.component);
    writer.put_u32(edit.offset);
    writer.put_u8(static_cast<std::uint8_t>(edit.type));
    writer.put_u64(edit.bits);
}

std::expected<ComponentEdit, std::string> decode_edit(ByteReader& reader) {
    ComponentEdit edit;
    std::uint8_t type = 0;
    if (!reader.get_u32(edit.entity.index) || !reader.get_u32(edit.entity.generation) ||
        !reader.get_u32(edit.component) || !reader.get_u32(edit.offset) || !reader.get_u8(type) ||
        !reader.get_u64(edit.bits)) {
        return std::unexpected("recording ends inside a component edit");
    }
    if (type > max_field_type) {
        return std::unexpected("recording holds an unknown field type " + std::to_string(type));
    }
    edit.type = static_cast<ecs::FieldType>(type);
    return edit;
}

void encode_identity(ByteWriter& writer, const RecordingIdentity& identity) {
    writer.put_u8(static_cast<std::uint8_t>(identity.merge_order));
    writer.put_u8(static_cast<std::uint8_t>(identity.contact_order));
    writer.put_text(identity.git_commit.substr(0, max_recorded_commit_bytes));
}

std::expected<RecordingIdentity, std::string> decode_identity(ByteReader& reader) {
    std::uint8_t merge_order = 0;
    std::uint8_t contact_order = 0;
    RecordingIdentity identity;
    if (!reader.get_u8(merge_order) || !reader.get_u8(contact_order) ||
        !reader.get_text(identity.git_commit, max_recorded_commit_bytes)) {
        return std::unexpected("recording ends inside the build identity");
    }
    if (merge_order > max_merge_order) {
        return std::unexpected("recording holds an unknown merge order " + std::to_string(merge_order));
    }
    if (contact_order > max_contact_order) {
        return std::unexpected("recording holds an unknown contact order " + std::to_string(contact_order));
    }
    identity.merge_order = static_cast<core::MergeOrder>(merge_order);
    identity.contact_order = static_cast<core::ContactOrder>(contact_order);
    return identity;
}

std::string describe_orders(const RecordingIdentity& identity) {
    return std::string("merge order '") + core::merge_order_name(identity.merge_order) + "' and contact order '" +
           core::contact_order_name(identity.contact_order) + "'";
}

std::expected<void, std::string> decode_header(ByteReader& reader, Recording& recording) {
    for (const char expected : recording_magic) {
        std::uint8_t byte = 0;
        if (!reader.get_u8(byte) || static_cast<char>(byte) != expected) {
            return std::unexpected("not a strata recording (bad magic)");
        }
    }
    std::uint32_t version = 0;
    if (!reader.get_u32(version)) {
        return std::unexpected("recording ends inside the header");
    }
    if (version == recording_format_version_without_identity) {
        recording.identity.reset();
    } else if (version == recording_format_version) {
        auto identity = decode_identity(reader);
        if (!identity) {
            return std::unexpected(identity.error());
        }
        recording.identity = std::move(*identity);
    } else {
        return std::unexpected("unsupported recording format version " + std::to_string(version));
    }
    std::uint32_t parameter_count = 0;
    if (!reader.get_text(recording.scene, max_scene_name_bytes) || !reader.get_u64(recording.seed) ||
        !reader.get_u32(recording.entity_count) || !reader.get_u32(parameter_count)) {
        return std::unexpected("recording ends inside the header");
    }
    if (parameter_count > reader.remaining() / 8) {
        return std::unexpected("recording declares more parameters than it holds");
    }
    recording.parameters.resize(parameter_count);
    for (double& parameter : recording.parameters) {
        std::uint64_t bits = 0;
        reader.get_u64(bits);
        parameter = std::bit_cast<double>(bits);
    }
    return {};
}

std::expected<void, std::string> decode_frames(ByteReader& reader, Recording& recording) {
    std::uint64_t initial_hash = 0;
    std::uint64_t tick_count = 0;
    if (!reader.get_u64(initial_hash) || !reader.get_u64(tick_count)) {
        return std::unexpected("recording ends before the tick stream");
    }
    if (tick_count > reader.remaining() / (frame_header_bytes + 8)) {
        return std::unexpected("recording declares more ticks than it holds");
    }
    recording.hashes.reserve(static_cast<std::size_t>(tick_count) + 1);
    recording.hashes.push_back(initial_hash);
    recording.frames.reserve(static_cast<std::size_t>(tick_count));
    for (std::uint64_t index = 0; index < tick_count; ++index) {
        InputFrame frame;
        std::uint32_t edit_count = 0;
        if (!reader.get_u64(frame.tick) || !reader.get_u32(edit_count)) {
            return std::unexpected("recording ends inside the frame of tick " + std::to_string(index));
        }
        if (frame.tick != index) {
            return std::unexpected("frame " + std::to_string(index) + " is labelled tick " + std::to_string(frame.tick));
        }
        if (edit_count > reader.remaining() / edit_record_bytes) {
            return std::unexpected("frame " + std::to_string(index) + " declares more edits than the file holds");
        }
        frame.edits.reserve(edit_count);
        for (std::uint32_t edit = 0; edit < edit_count; ++edit) {
            auto decoded = decode_edit(reader);
            if (!decoded) {
                return std::unexpected(decoded.error());
            }
            frame.edits.push_back(*decoded);
        }
        std::uint64_t hash = 0;
        if (!reader.get_u64(hash)) {
            return std::unexpected("recording ends before the hash of tick " + std::to_string(index + 1));
        }
        recording.frames.push_back(std::move(frame));
        recording.hashes.push_back(hash);
    }
    return {};
}

}

RecordingIdentity this_build_recording_identity() {
    RecordingIdentity identity;
    identity.merge_order = core::build_merge_order;
    identity.contact_order = core::build_contact_order;
    identity.git_commit = std::string(core::build_info().git_commit.substr(0, max_recorded_commit_bytes));
    return identity;
}

std::vector<std::byte> encode_recording(const Recording& recording) {
    ByteWriter writer;
    for (const char character : recording_magic) {
        writer.put_u8(static_cast<std::uint8_t>(character));
    }
    if (recording.identity) {
        writer.put_u32(recording_format_version);
        encode_identity(writer, *recording.identity);
    } else {
        writer.put_u32(recording_format_version_without_identity);
    }
    writer.put_text(recording.scene);
    writer.put_u64(recording.seed);
    writer.put_u32(recording.entity_count);
    writer.put_u32(static_cast<std::uint32_t>(recording.parameters.size()));
    for (const double parameter : recording.parameters) {
        writer.put_u64(std::bit_cast<std::uint64_t>(parameter));
    }
    writer.put_u64(recording.hashes.empty() ? 0 : recording.hashes.front());
    writer.put_u64(recording.frames.size());
    for (std::size_t index = 0; index < recording.frames.size(); ++index) {
        const InputFrame& frame = recording.frames[index];
        writer.put_u64(frame.tick);
        writer.put_u32(static_cast<std::uint32_t>(frame.edits.size()));
        for (const ComponentEdit& edit : frame.edits) {
            encode_edit(writer, edit);
        }
        writer.put_u64(index + 1 < recording.hashes.size() ? recording.hashes[index + 1] : 0);
    }
    const std::uint64_t checksum = core::hash_bytes(std::span<const std::byte>(writer.bytes()));
    writer.put_u64(checksum);
    return std::move(writer.bytes());
}

std::expected<Recording, std::string> decode_recording(std::span<const std::byte> bytes) {
    if (bytes.size() < checksum_bytes) {
        return std::unexpected("recording is too short");
    }
    const std::span<const std::byte> body = bytes.first(bytes.size() - checksum_bytes);
    ByteReader trailer(bytes.last(checksum_bytes));
    std::uint64_t stored_checksum = 0;
    trailer.get_u64(stored_checksum);
    ByteReader reader(body);
    Recording recording;
    if (auto header = decode_header(reader, recording); !header) {
        return std::unexpected(header.error());
    }
    if (core::hash_bytes(body) != stored_checksum) {
        return std::unexpected("recording checksum does not match its contents");
    }
    if (auto frames = decode_frames(reader, recording); !frames) {
        return std::unexpected(frames.error());
    }
    if (reader.remaining() != 0) {
        return std::unexpected("recording has " + std::to_string(reader.remaining()) + " unexpected trailing bytes");
    }
    return recording;
}

std::expected<void, std::string> save_recording(const std::string& path, const Recording& recording) {
    const std::vector<std::byte> bytes = encode_recording(recording);
    std::FILE* file = std::fopen(path.c_str(), "wb");
    if (file == nullptr) {
        return std::unexpected("cannot open '" + path + "' for writing");
    }
    const std::size_t written = std::fwrite(bytes.data(), 1, bytes.size(), file);
    const int closed = std::fclose(file);
    if (written != bytes.size() || closed != 0) {
        return std::unexpected("failed writing '" + path + "'");
    }
    return {};
}

std::expected<Recording, std::string> load_recording(const std::string& path) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return std::unexpected("cannot open '" + path + "' for reading");
    }
    std::vector<std::byte> bytes;
    std::array<std::byte, 65536> buffer{};
    for (;;) {
        const std::size_t read = std::fread(buffer.data(), 1, buffer.size(), file);
        bytes.insert(bytes.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(read));
        if (read < buffer.size()) {
            break;
        }
    }
    const bool failed = std::ferror(file) != 0;
    std::fclose(file);
    if (failed) {
        return std::unexpected("failed reading '" + path + "'");
    }
    auto recording = decode_recording(bytes);
    if (!recording) {
        return std::unexpected("'" + path + "': " + recording.error());
    }
    return recording;
}

std::expected<void, std::string> check_recording_identity(const Recording& recording) {
    if (!recording.identity) {
        return {};
    }
    const RecordingIdentity here = this_build_recording_identity();
    if (recording.identity->merge_order != here.merge_order ||
        recording.identity->contact_order != here.contact_order) {
        return std::unexpected("recording was written by a build with " + describe_orders(*recording.identity) +
                               ", but this build uses " + describe_orders(here) +
                               "; replay it with a build of the same variant");
    }
    return {};
}

std::optional<std::string> recording_identity_warning(const Recording& recording) {
    if (!recording.identity) {
        return std::string("recording uses format version ") +
               std::to_string(recording_format_version_without_identity) +
               ", which stores no build identity; a different merge or contact order shows up only as a divergence";
    }
    const std::string here = this_build_recording_identity().git_commit;
    if (recording.identity->git_commit != here) {
        return "recording was written at commit " + recording.identity->git_commit + ", this build is commit " + here +
               "; merge and contact order match, so the replay continues";
    }
    return std::nullopt;
}

}
