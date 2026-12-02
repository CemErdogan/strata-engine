#include "layout_spec.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <cstdio>

namespace strata::studio {
namespace {

constexpr const char* handler_name = "StrataLayout";
constexpr std::uint64_t fnv_offset = 14695981039346656037ULL;
constexpr std::uint64_t fnv_prime = 1099511628211ULL;

constexpr std::uint64_t mix_bytes(std::uint64_t hash, std::string_view bytes) noexcept {
    for (const char byte : bytes) {
        hash = (hash ^ static_cast<std::uint8_t>(byte)) * fnv_prime;
    }
    return hash;
}

constexpr std::uint64_t mix_value(std::uint64_t hash, std::uint64_t value) noexcept {
    for (int shift = 0; shift < 64; shift += 8) {
        hash = (hash ^ ((value >> shift) & 0xFFU)) * fnv_prime;
    }
    return hash;
}

constexpr std::uint64_t per_mille(float fraction) noexcept {
    return static_cast<std::uint64_t>(fraction * 1000.0F + 0.5F);
}

void clear_all(ImGuiContext*, ImGuiSettingsHandler* handler) {
    auto* record = static_cast<LayoutRecord*>(handler->UserData);
    record->found = false;
    record->signature = 0;
}

void* read_open(ImGuiContext*, ImGuiSettingsHandler* handler, const char*) {
    return handler->UserData;
}

void read_line(ImGuiContext*, ImGuiSettingsHandler*, void* entry, const char* line) {
    auto* record = static_cast<LayoutRecord*>(entry);
    unsigned long long value = 0;
    if (std::sscanf(line, "Signature=%llx", &value) == 1) {
        record->signature = value;
        record->found = true;
    }
}

void write_all(ImGuiContext*, ImGuiSettingsHandler* handler, ImGuiTextBuffer* out) {
    out->appendf("[%s][Main]\nSignature=%016llx\n\n", handler->TypeName,
                 static_cast<unsigned long long>(layout_signature()));
}

}

std::uint64_t layout_signature() noexcept {
    std::uint64_t hash = mix_value(fnv_offset, layout_version);
    for (const DockEntry& entry : default_dock_entries) {
        hash = mix_bytes(hash, entry.title);
        hash = mix_value(hash, static_cast<std::uint64_t>(entry.area));
    }
    hash = mix_value(hash, per_mille(left_column_fraction));
    hash = mix_value(hash, per_mille(left_bottom_fraction));
    hash = mix_value(hash, per_mille(right_column_fraction));
    hash = mix_value(hash, per_mille(bottom_row_fraction));
    return hash;
}

bool layout_is_current(const LayoutRecord& record) noexcept {
    return record.found && record.signature == layout_signature();
}

void register_layout_handler(LayoutRecord* record) {
    ImGuiSettingsHandler handler;
    handler.TypeName = handler_name;
    handler.TypeHash = ImHashStr(handler_name);
    handler.ClearAllFn = clear_all;
    handler.ReadOpenFn = read_open;
    handler.ReadLineFn = read_line;
    handler.WriteAllFn = write_all;
    handler.UserData = record;
    ImGui::AddSettingsHandler(&handler);
}

}
