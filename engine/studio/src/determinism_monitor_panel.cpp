#include "determinism_monitor_panel.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "theme.h"

namespace strata::studio {
namespace {

constexpr float cell_size = 11.0F;
constexpr float cell_gap = 2.0F;
constexpr std::size_t recent_rows = 8;
constexpr ImVec4 ok_color = ImVec4(0.36F, 0.78F, 0.52F, 1.0F);

ImVec4 failure_color() {
    return theme::severity_color(core::LogSeverity::error);
}

ImU32 to_u32(ImVec4 color) {
    return ImGui::ColorConvertFloat4ToU32(color);
}

std::string hash_text(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
    return text;
}

}

void DeterminismMonitorPanel::draw_controls(EditorModel& model) {
    bool enabled = model.monitor.enabled();
    if (ImGui::Checkbox("Run shadow world", &enabled)) {
        if (enabled) {
            enable_monitor(model, default_shadow_threads(model));
        } else {
            disable_monitor(model);
        }
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::muted_text(), "shadow threads");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70.0F);
    const std::uint32_t shown = model.monitor.enabled() ? model.monitor.threads() : default_shadow_threads(model);
    const std::string current = std::to_string(shown);
    if (ImGui::BeginCombo("##shadow_threads", current.c_str())) {
        for (const std::uint32_t choice : model.thread_choices) {
            const std::string label = std::to_string(choice);
            if (ImGui::Selectable(label.c_str(), choice == shown)) {
                enable_monitor(model, choice);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::TextColored(theme::muted_text(), "live threads %u", model.threads);
}

void DeterminismMonitorPanel::draw_readout(const EditorModel& model) {
    const DeterminismMonitor& monitor = model.monitor;
    if (!monitor.enabled()) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::muted_text());
        ImGui::TextWrapped("The shadow world is off. When it runs, the same scene and seed are stepped on the main "
                           "thread at another thread count with the same input frames, and every tick compares the "
                           "two 64-bit state hashes.");
        ImGui::PopStyleColor();
        return;
    }
    const auto live = sim::scene_state_hash(model.state);
    const bool synced = monitor.has_shadow() && monitor.shadow_tick() == model.state.tick;
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::muted_text(), "live    %2u threads  tick %llu", model.threads,
                       static_cast<unsigned long long>(model.state.tick));
    ImGui::SameLine();
    ImGui::TextUnformatted(live ? hash_text(*live).c_str() : "n/a");
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::muted_text(), "shadow  %2u threads  tick %llu", monitor.threads(),
                       static_cast<unsigned long long>(monitor.has_shadow() ? monitor.shadow_tick() : 0));
    ImGui::SameLine();
    const auto shadow = monitor.shadow_hash();
    ImGui::TextUnformatted(shadow ? hash_text(*shadow).c_str() : "n/a");

    if (!synced) {
        ImGui::TextColored(theme::severity_color(core::LogSeverity::warn), "shadow world is catching up");
    } else if (monitor.first_divergence()) {
        ImGui::TextColored(failure_color(), "DIVERGED at tick %llu",
                           static_cast<unsigned long long>(monitor.first_divergence()->tick));
    } else if (live && shadow && *live == *shadow) {
        ImGui::TextColored(ok_color, "MATCH on every compared tick (%llu of %llu)",
                           static_cast<unsigned long long>(monitor.matching_ticks()),
                           static_cast<unsigned long long>(monitor.compared_ticks()));
    }
    if (const auto& first = monitor.first_divergence()) {
        ImGui::TextColored(failure_color(), "first diverging tick %llu   live %s   shadow %s",
                           static_cast<unsigned long long>(first->tick), hash_text(first->live).c_str(),
                           hash_text(first->shadow).c_str());
    }
}

void DeterminismMonitorPanel::draw_strip(const EditorModel& model) {
    const DeterminismMonitor& monitor = model.monitor;
    if (!monitor.enabled()) {
        return;
    }
    ImGui::SeparatorText("Per-tick comparison, newest on the right");
    const auto& entries = monitor.entries();
    if (entries.empty()) {
        ImGui::TextColored(theme::muted_text(), "no tick compared yet");
        return;
    }
    const float pitch = cell_size + cell_gap;
    const float width = ImGui::GetContentRegionAvail().x;
    const std::size_t per_row = std::max<std::size_t>(1, static_cast<std::size_t>(width / pitch));
    const std::size_t rows = (entries.size() + per_row - 1) / per_row;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(width, static_cast<float>(rows) * pitch));
    ImDrawList* list = ImGui::GetWindowDrawList();
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const bool window_hovered = ImGui::IsWindowHovered();
    for (std::size_t index = 0; index < entries.size(); ++index) {
        const MonitorEntry& entry = entries[index];
        const float x = origin.x + static_cast<float>(index % per_row) * pitch;
        const float y = origin.y + static_cast<float>(index / per_row) * pitch;
        const ImVec2 low(x, y);
        const ImVec2 high(x + cell_size, y + cell_size);
        list->AddRectFilled(low, high, to_u32(entry.match() ? ok_color : failure_color()), 2.0F);
        const bool is_first = monitor.first_divergence() && monitor.first_divergence()->tick == entry.tick;
        if (is_first) {
            list->AddRect(ImVec2(x - 2.0F, y - 2.0F), ImVec2(x + cell_size + 2.0F, y + cell_size + 2.0F),
                          to_u32(ImVec4(1.0F, 1.0F, 1.0F, 1.0F)), 3.0F, 0, 2.0F);
        }
        if (window_hovered && mouse.x >= low.x && mouse.x < high.x && mouse.y >= low.y && mouse.y < high.y) {
            ImGui::SetTooltip("tick %llu\nlive   %s\nshadow %s", static_cast<unsigned long long>(entry.tick),
                              hash_text(entry.live).c_str(), hash_text(entry.shadow).c_str());
        }
    }
}

void DeterminismMonitorPanel::draw_recent_table(const EditorModel& model) {
    const auto& entries = model.monitor.entries();
    if (!model.monitor.enabled() || entries.empty()) {
        return;
    }
    ImGui::SeparatorText("Latest ticks");
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                      ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings;
    if (!ImGui::BeginTable("##recent_ticks", 4, flags)) {
        return;
    }
    ImGui::TableSetupColumn("Tick", ImGuiTableColumnFlags_WidthStretch, 0.7F);
    ImGui::TableSetupColumn("Live", ImGuiTableColumnFlags_WidthStretch, 1.6F);
    ImGui::TableSetupColumn("Shadow", ImGuiTableColumnFlags_WidthStretch, 1.6F);
    ImGui::TableSetupColumn("Equal", ImGuiTableColumnFlags_WidthStretch, 0.6F);
    ImGui::TableHeadersRow();
    const std::size_t shown = std::min(recent_rows, entries.size());
    for (std::size_t offset = 0; offset < shown; ++offset) {
        const MonitorEntry& entry = entries[entries.size() - 1 - offset];
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::Text("%llu", static_cast<unsigned long long>(entry.tick));
        ImGui::TableSetColumnIndex(1);
        ImGui::TextUnformatted(hash_text(entry.live).c_str());
        ImGui::TableSetColumnIndex(2);
        ImGui::TextUnformatted(hash_text(entry.shadow).c_str());
        ImGui::TableSetColumnIndex(3);
        ImGui::TextColored(entry.match() ? ok_color : failure_color(), entry.match() ? "yes" : "NO");
    }
    ImGui::EndTable();
}

void DeterminismMonitorPanel::draw(bool* open, EditorModel& model) {
    if (ImGui::Begin("Determinism Monitor", open)) {
        draw_controls(model);
        ImGui::Spacing();
        draw_readout(model);
        draw_strip(model);
        draw_recent_table(model);
    }
    ImGui::End();
}

}
