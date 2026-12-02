#pragma once

#include <imgui.h>

#include "theme.h"

namespace strata::studio {

inline void hint_text(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, theme::muted_text());
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

inline void muted_line(const char* text) {
    ImGui::TextColored(theme::muted_text(), "%s", text);
}

inline void section_heading(const char* text) {
    ImGui::Spacing();
    ImGui::SeparatorText(text);
}

}
