#include "console_panel.h"

#include <imgui.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "panel_widgets.h"
#include "theme.h"

namespace strata::studio {
namespace {

constexpr const char* severity_items = "trace\0debug\0info\0warn\0error\0";

bool contains_ignoring_case(const std::string& haystack, const char* needle) {
    const std::size_t length = std::strlen(needle);
    if (length == 0) {
        return true;
    }
    const auto found = std::search(haystack.begin(), haystack.end(), needle, needle + length,
                                   [](char left, char right) {
                                       return std::tolower(static_cast<unsigned char>(left)) ==
                                              std::tolower(static_cast<unsigned char>(right));
                                   });
    return found != haystack.end();
}

}

void ConsolePanel::draw(bool* open, core::LogBuffer& log) {
    if (ImGui::Begin("Console", open)) {
        ImGui::SetNextItemWidth(260.0F);
        ImGui::InputTextWithHint("##filter", "filter text", filter_text_.data(), filter_text_.size());
        ImGui::SameLine();
        ImGui::SetNextItemWidth(100.0F);
        ImGui::Combo("##severity", &minimum_severity_, severity_items);
        ImGui::SameLine();
        ImGui::Checkbox("Follow", &follow_tail_);
        ImGui::SameLine();
        if (ImGui::Button("Clear")) {
            log.clear();
        }

        const std::vector<core::LogEntry> entries = log.snapshot();
        std::vector<const core::LogEntry*> visible;
        visible.reserve(entries.size());
        for (const core::LogEntry& entry : entries) {
            if (static_cast<int>(entry.severity) >= minimum_severity_ &&
                contains_ignoring_case(entry.message, filter_text_.data())) {
                visible.push_back(&entry);
            }
        }
        ImGui::SameLine();
        ImGui::TextColored(theme::muted_text(), "%zu of %zu", visible.size(), entries.size());

        ImGui::Separator();
        ImGui::BeginChild("##console_lines", ImVec2(0.0F, 0.0F), ImGuiChildFlags_None,
                          ImGuiWindowFlags_HorizontalScrollbar);
        if (visible.empty()) {
            hint_text(entries.empty() ? "No messages yet. Engine events appear here as they happen."
                                      : "No message matches the filter. Clear the filter text or lower the severity.");
        }
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(visible.size()));
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const core::LogEntry& entry = *visible[static_cast<std::size_t>(row)];
                ImGui::TextColored(theme::muted_text(), "%05llu", static_cast<unsigned long long>(entry.sequence));
                ImGui::SameLine();
                const std::string_view name = core::severity_name(entry.severity);
                ImGui::TextColored(theme::severity_color(entry.severity), "%-5.*s", static_cast<int>(name.size()),
                                   name.data());
                ImGui::SameLine();
                ImGui::TextUnformatted(entry.message.c_str());
            }
        }
        if (follow_tail_) {
            ImGui::SetScrollHereY(1.0F);
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

}
