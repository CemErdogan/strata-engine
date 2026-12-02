#include "snapshot_inspector_panel.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "snapshot_model.h"
#include "theme.h"

namespace strata::studio {
namespace {

constexpr float bars_height_maximum = 96.0F;
constexpr float bars_height_minimum = 44.0F;
constexpr float bars_reserved_below = 34.0F;
constexpr float bar_gap = 1.0F;
constexpr ImVec4 referenced_color = ImVec4(0.55F, 0.62F, 0.72F, 0.55F);

ImU32 to_u32(ImVec4 color) {
    return ImGui::ColorConvertFloat4ToU32(color);
}

std::string format_bytes(double bytes) {
    char text[32];
    if (bytes >= 1024.0 * 1024.0) {
        std::snprintf(text, sizeof(text), "%.2f MiB", bytes / (1024.0 * 1024.0));
    } else if (bytes >= 1024.0) {
        std::snprintf(text, sizeof(text), "%.1f KiB", bytes / 1024.0);
    } else {
        std::snprintf(text, sizeof(text), "%.0f B", bytes);
    }
    return text;
}

void draw_slot_bars(const SnapshotView& view) {
    const float width = std::max(ImGui::GetContentRegionAvail().x, 60.0F);
    const float bars_height = std::clamp(ImGui::GetContentRegionAvail().y - bars_reserved_below, bars_height_minimum,
                                         bars_height_maximum);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##slot_bars", ImVec2(width, bars_height));
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->AddRectFilled(origin, ImVec2(origin.x + width, origin.y + bars_height),
                        to_u32(ImGui::GetStyleColorVec4(ImGuiCol_FrameBg)), 4.0F);
    if (view.rows.empty() || view.largest_slot_bytes == 0) {
        return;
    }
    const float slot_width = width / static_cast<float>(view.capacity);
    const float inner = bars_height - 8.0F;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    for (const SnapshotRow& row : view.rows) {
        const float x = origin.x + static_cast<float>(row.age) * slot_width;
        const float scale = inner / static_cast<float>(view.largest_slot_bytes);
        const float copied = static_cast<float>(row.stats.copied_bytes()) * scale;
        const float referenced = static_cast<float>(row.stats.referenced_bytes()) * scale;
        const float bottom = origin.y + bars_height - 4.0F;
        const float x_end = x + std::max(slot_width - bar_gap, 1.0F);
        list->AddRectFilled(ImVec2(x, bottom - copied), ImVec2(x_end, bottom), to_u32(theme::accent()));
        list->AddRectFilled(ImVec2(x, bottom - copied - referenced), ImVec2(x_end, bottom - copied),
                            to_u32(referenced_color));
        if (ImGui::IsItemHovered() && mouse.x >= x && mouse.x < x + slot_width) {
            ImGui::SetTooltip("tick %llu\ncopied %s\nreferenced %s\ndirty chunks %u of %u",
                              static_cast<unsigned long long>(row.stats.tick),
                              format_bytes(static_cast<double>(row.stats.copied_bytes())).c_str(),
                              format_bytes(static_cast<double>(row.stats.referenced_bytes())).c_str(),
                              row.stats.dirty_chunks, row.stats.chunks);
        }
    }
}

void draw_slot_table(const SnapshotView& view) {
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                      ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY |
                                      ImGuiTableFlags_NoSavedSettings;
    if (!ImGui::BeginTable("##slots", 8, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Tick", ImGuiTableColumnFlags_WidthStretch, 0.8F);
    ImGui::TableSetupColumn("Chunks", ImGuiTableColumnFlags_WidthStretch, 0.8F);
    ImGui::TableSetupColumn("Dirty", ImGuiTableColumnFlags_WidthStretch, 0.9F);
    ImGui::TableSetupColumn("Copied cols", ImGuiTableColumnFlags_WidthStretch, 1.0F);
    ImGui::TableSetupColumn("Ref cols", ImGuiTableColumnFlags_WidthStretch, 0.9F);
    ImGui::TableSetupColumn("Copied", ImGuiTableColumnFlags_WidthStretch, 1.1F);
    ImGui::TableSetupColumn("Referenced", ImGuiTableColumnFlags_WidthStretch, 1.1F);
    ImGui::TableSetupColumn("Slot total", ImGuiTableColumnFlags_WidthStretch, 1.1F);
    ImGui::TableHeadersRow();
    for (auto row = view.rows.rbegin(); row != view.rows.rend(); ++row) {
        const ecs::SnapshotSlotStats& stats = row->stats;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::Text("%llu", static_cast<unsigned long long>(stats.tick));
        ImGui::TableSetColumnIndex(1);
        ImGui::Text("%u", stats.chunks);
        ImGui::TableSetColumnIndex(2);
        ImGui::Text("%.0f%%", stats.dirty_chunk_ratio() * 100.0);
        ImGui::TableSetColumnIndex(3);
        ImGui::Text("%u", stats.copied_columns);
        ImGui::TableSetColumnIndex(4);
        ImGui::Text("%u", stats.referenced_columns);
        ImGui::TableSetColumnIndex(5);
        ImGui::TextUnformatted(format_bytes(static_cast<double>(stats.copied_bytes())).c_str());
        ImGui::TableSetColumnIndex(6);
        ImGui::TextUnformatted(format_bytes(static_cast<double>(stats.referenced_bytes())).c_str());
        ImGui::TableSetColumnIndex(7);
        ImGui::TextUnformatted(format_bytes(static_cast<double>(stats.slot_bytes())).c_str());
    }
    ImGui::EndTable();
}

}

void SnapshotInspectorPanel::draw(bool* open, EditorModel& model) {
    if (ImGui::Begin("Snapshot Inspector", open)) {
        const ecs::SnapshotRing* ring = model.state.simulation ? model.state.simulation->snapshot_ring() : nullptr;
        const SnapshotView view = build_snapshot_view(ring);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(theme::muted_text(), "mode");
        ImGui::SameLine();
        if (ImGui::RadioButton("Full", model.history.mode == ecs::SnapshotMode::full)) {
            set_history_mode(model, ecs::SnapshotMode::full);
        }
        ImGui::SameLine();
        if (ImGui::RadioButton("Dirty chunks", model.history.mode == ecs::SnapshotMode::dirty)) {
            set_history_mode(model, ecs::SnapshotMode::dirty);
        }
        ImGui::SameLine(0.0F, 18.0F);
        bool keep = model.history.enabled;
        if (ImGui::Checkbox("Keep history", &keep)) {
            set_history_enabled(model, keep);
        }
        if (!view.enabled) {
            ImGui::PushStyleColor(ImGuiCol_Text, theme::muted_text());
            ImGui::TextWrapped("No snapshot ring exists. Tick \"Keep history\" to store a snapshot after every tick. "
                               "Changing the mode starts a new ring at the current tick.");
            ImGui::PopStyleColor();
        } else {
            ImGui::Text("%u of %u slots", view.occupancy, view.capacity);
            ImGui::SameLine(0.0F, 18.0F);
            ImGui::TextColored(theme::muted_text(), "dirty chunks  mean %.0f%%  newest %.0f%%",
                               view.mean_dirty_ratio * 100.0, view.newest_dirty_ratio * 100.0);
            ImGui::TextColored(theme::muted_text(), "columns  copied %llu  referenced %llu",
                               static_cast<unsigned long long>(view.copied_columns),
                               static_cast<unsigned long long>(view.referenced_columns));
            ImGui::SameLine(0.0F, 18.0F);
            ImGui::TextColored(theme::muted_text(), "bytes  copied %s  referenced %s",
                               format_bytes(static_cast<double>(view.copied_bytes)).c_str(),
                               format_bytes(static_cast<double>(view.referenced_bytes)).c_str());
            ImGui::TextColored(theme::muted_text(), "pool  %zu live blocks  %s payload  %s reserved",
                               view.pool.live_blocks, format_bytes(static_cast<double>(view.pool.live_payload_bytes)).c_str(),
                               format_bytes(static_cast<double>(view.pool.reserved_bytes)).c_str());
            ImGui::Spacing();
            ImGui::TextColored(theme::muted_text(), "per slot, oldest on the left: copied (teal), referenced (grey)");
            draw_slot_bars(view);
            ImGui::Spacing();
            draw_slot_table(view);
        }
    }
    ImGui::End();
}

}
