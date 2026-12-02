#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace strata::studio {

enum class EditorLook : std::uint8_t { strata, imgui_dark, imgui_classic };

inline constexpr EditorLook default_editor_look = EditorLook::imgui_classic;

inline constexpr std::string_view editor_look_names = "strata, imgui-dark or imgui-classic";

constexpr std::optional<EditorLook> parse_editor_look(std::string_view name) noexcept {
    if (name == "strata") {
        return EditorLook::strata;
    }
    if (name == "imgui-dark") {
        return EditorLook::imgui_dark;
    }
    if (name == "imgui-classic") {
        return EditorLook::imgui_classic;
    }
    return std::nullopt;
}

}
