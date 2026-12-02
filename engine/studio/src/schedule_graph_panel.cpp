#include "schedule_graph_panel.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "theme.h"

namespace strata::studio {
namespace {

constexpr float box_height = 46.0F;
constexpr float row_gap = 12.0F;
constexpr float min_box_width = 78.0F;
constexpr float max_box_width = 190.0F;
constexpr float column_gap = 28.0F;
constexpr float margin = 8.0F;
constexpr float header_height = 24.0F;

ImU32 with_alpha(ImVec4 color, float alpha) {
    color.w = alpha;
    return ImGui::ColorConvertFloat4ToU32(color);
}

ImVec4 resource_color() {
    return ImVec4(0.91F, 0.66F, 0.22F, 1.0F);
}

std::string join(const std::vector<std::string>& names) {
    std::string text;
    for (const std::string& name : names) {
        if (!text.empty()) {
            text += ", ";
        }
        text += name;
    }
    return text;
}

std::string reason_text(const ScheduleConflictView& conflict) {
    std::string text = join(conflict.components);
    if (!conflict.resources.empty()) {
        if (!text.empty()) {
            text += "; ";
        }
        text += "resource " + join(conflict.resources);
    }
    return text;
}

struct BoxRect {
    ImVec2 min;
    ImVec2 max;
};

void draw_clipped_text(ImDrawList* list, const BoxRect& rect, float inset, float y, ImU32 color,
                       const std::string& text) {
    const float room = rect.max.x - rect.min.x - 2.0F * inset;
    const float width = ImGui::CalcTextSize(text.c_str()).x;
    const float scale = width > room ? std::max(0.55F, room / width) : 1.0F;
    list->PushClipRect(ImVec2(rect.min.x + inset, rect.min.y), ImVec2(rect.max.x - inset, rect.max.y), true);
    list->AddText(ImGui::GetFont(), ImGui::GetFontSize() * scale, ImVec2(rect.min.x + inset, y + (1.0F - scale) * 0.5F * ImGui::GetFontSize()), color, text.c_str());
    list->PopClipRect();
}

void list_access(const char* title, const std::vector<std::string>& names) {
    if (!names.empty()) {
        ImGui::TextColored(theme::muted_text(), "%s", title);
        ImGui::SameLine();
        ImGui::TextUnformatted(join(names).c_str());
    }
}

}

void ScheduleGraphPanel::draw_graph(const ScheduleView& view) {
    const std::size_t stage_count = view.stages.size();
    std::size_t tallest = 1;
    for (const auto& stage : view.stages) {
        tallest = std::max(tallest, stage.size());
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    const float available_width = ImGui::GetContentRegionAvail().x - 2.0F * style.WindowPadding.x -
                                  style.ScrollbarSize - 2.0F * margin;
    const float width_fit = (available_width - column_gap * static_cast<float>(stage_count - 1)) /
                            static_cast<float>(stage_count);
    const float box_width = std::clamp(width_fit, min_box_width, max_box_width);
    const float canvas_width = 2.0F * margin + static_cast<float>(stage_count) * box_width +
                               column_gap * static_cast<float>(stage_count - 1);
    const float canvas_height = header_height + 2.0F * margin +
                                static_cast<float>(tallest) * (box_height + row_gap);

    ImGui::BeginChild("##schedule_canvas", ImVec2(0.0F, canvas_height + 2.0F * style.WindowPadding.y + style.ScrollbarSize + 2.0F),
                      ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##canvas", ImVec2(canvas_width, canvas_height));
    ImDrawList* list = ImGui::GetWindowDrawList();

    std::vector<BoxRect> boxes(view.systems.size());
    for (const ScheduleSystemView& system : view.systems) {
        const float x = origin.x + margin + static_cast<float>(system.stage) * (box_width + column_gap);
        const float y = origin.y + header_height + margin + static_cast<float>(system.row) * (box_height + row_gap);
        boxes[system.index] = BoxRect{ImVec2(x, y), ImVec2(x + box_width, y + box_height)};
    }

    const ImVec4 muted = theme::muted_text();
    for (std::size_t stage = 0; stage < stage_count; ++stage) {
        const float x = origin.x + margin + static_cast<float>(stage) * (box_width + column_gap);
        char label[32];
        std::snprintf(label, sizeof(label), "stage %zu", stage);
        list->AddText(ImVec2(x, origin.y + 4.0F), ImGui::ColorConvertFloat4ToU32(muted), label);
        list->AddLine(ImVec2(x, origin.y + header_height), ImVec2(x + box_width, origin.y + header_height),
                      with_alpha(muted, 0.35F));
    }

    if (selected_ && *selected_ >= view.systems.size()) {
        selected_.reset();
    }
    const ImVec2 mouse = ImGui::GetMousePos();
    std::optional<std::uint32_t> hovered;
    for (const ScheduleSystemView& system : view.systems) {
        const BoxRect& rect = boxes[system.index];
        if (ImGui::IsItemHovered() && mouse.x >= rect.min.x && mouse.x <= rect.max.x && mouse.y >= rect.min.y &&
            mouse.y <= rect.max.y) {
            hovered = system.index;
        }
    }
    if (hovered && ImGui::IsItemClicked()) {
        if (selected_ == hovered) {
            selected_.reset();
        } else {
            selected_ = hovered;
        }
    } else if (!hovered && ImGui::IsItemClicked()) {
        selected_.reset();
    }
    const std::optional<std::uint32_t> focus = hovered ? hovered : selected_;

    for (const ScheduleConflictView& conflict : view.conflicts) {
        const bool touches_focus = focus && (conflict.earlier == *focus || conflict.later == *focus);
        const bool resource_only = conflict.components.empty();
        ImVec4 color = resource_only ? resource_color() : theme::accent();
        float alpha = conflict.forces_stage ? 0.85F : 0.28F;
        float thickness = conflict.forces_stage ? 2.2F : 1.2F;
        if (focus) {
            alpha = touches_focus ? 1.0F : 0.10F;
            thickness = touches_focus ? 2.8F : 1.0F;
        }
        const BoxRect& from = boxes[conflict.earlier];
        const BoxRect& to = boxes[conflict.later];
        const ImVec2 start(from.max.x, 0.5F * (from.min.y + from.max.y));
        const ImVec2 end(to.min.x, 0.5F * (to.min.y + to.max.y));
        const float reach = std::max(24.0F, 0.45F * (end.x - start.x));
        list->AddBezierCubic(start, ImVec2(start.x + reach, start.y), ImVec2(end.x - reach, end.y), end,
                             with_alpha(color, alpha), thickness);
        list->AddCircleFilled(end, 3.0F, with_alpha(color, alpha));
    }

    for (const ScheduleSystemView& system : view.systems) {
        const BoxRect& rect = boxes[system.index];
        const bool is_focus = focus && *focus == system.index;
        list->AddRectFilled(rect.min, rect.max, ImGui::ColorConvertFloat4ToU32(ImGui::GetStyleColorVec4(ImGuiCol_FrameBg)), 5.0F);
        list->AddRectFilled(rect.min, ImVec2(rect.min.x + 5.0F, rect.max.y), ImGui::ColorConvertFloat4ToU32(theme::series_color(system.stage)), 5.0F,
                            ImDrawFlags_RoundCornersLeft);
        list->AddRect(rect.min, rect.max, is_focus ? ImGui::ColorConvertFloat4ToU32(theme::accent()) : with_alpha(muted, 0.5F), 5.0F, 0,
                      is_focus ? 2.0F : 1.0F);
        const ImU32 text_color = ImGui::GetColorU32(ImGuiCol_Text);
        draw_clipped_text(list, rect, 10.0F, rect.min.y + 6.0F, text_color, system.name);
        char detail[64];
        std::snprintf(detail, sizeof(detail), "system %u", system.index);
        draw_clipped_text(list, rect, 10.0F, rect.min.y + 6.0F + ImGui::GetTextLineHeight() + 2.0F,
                          ImGui::ColorConvertFloat4ToU32(muted), detail);
    }

    if (hovered) {
        const ScheduleSystemView& system = view.systems[*hovered];
        ImGui::BeginTooltip();
        ImGui::Text("%s (system %u, stage %u)", system.name.c_str(), system.index, system.stage);
        list_access("reads components", system.component_reads);
        list_access("writes components", system.component_writes);
        list_access("reads resources", system.resource_reads);
        list_access("writes resources", system.resource_writes);
        if (system.records_commands) {
            ImGui::TextColored(muted, "records structural commands (applied after the last stage)");
        }
        ImGui::EndTooltip();
    }
    ImGui::EndChild();
}

void ScheduleGraphPanel::draw_conflict_table(const ScheduleView& view) {
    if (view.conflicts.empty()) {
        ImGui::TextColored(theme::muted_text(), "No two systems conflict, so every system is in stage 0.");
        return;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, theme::muted_text());
    ImGui::TextWrapped("Conflicts: write-write or write-read on a component or resource. A forcing conflict is the "
                       "one that placed the later system one stage after the earlier one.");
    ImGui::PopStyleColor();
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                      ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY |
                                      ImGuiTableFlags_NoSavedSettings;
    if (ImGui::BeginTable("##conflicts", 5, flags)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Later system", ImGuiTableColumnFlags_WidthStretch, 1.4F);
        ImGui::TableSetupColumn("Waits for", ImGuiTableColumnFlags_WidthStretch, 1.4F);
        ImGui::TableSetupColumn("Because of", ImGuiTableColumnFlags_WidthStretch, 2.6F);
        ImGui::TableSetupColumn("Stages", ImGuiTableColumnFlags_WidthStretch, 0.8F);
        ImGui::TableSetupColumn("Forcing", ImGuiTableColumnFlags_WidthStretch, 0.8F);
        ImGui::TableHeadersRow();
        for (const ScheduleConflictView& conflict : view.conflicts) {
            const ScheduleSystemView& later = view.systems[conflict.later];
            const ScheduleSystemView& earlier = view.systems[conflict.earlier];
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(later.name.c_str());
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(earlier.name.c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(reason_text(conflict).c_str());
            ImGui::TableSetColumnIndex(3);
            ImGui::Text("%u after %u", later.stage, earlier.stage);
            ImGui::TableSetColumnIndex(4);
            if (conflict.forces_stage) {
                ImGui::TextColored(theme::accent(), "yes");
            } else {
                ImGui::TextDisabled("no");
            }
        }
        ImGui::EndTable();
    }
}

void ScheduleGraphPanel::draw(bool* open, const EditorModel& model) {
    if (ImGui::Begin("Schedule Graph", open)) {
        if (!model.state.simulation) {
            ImGui::TextColored(theme::muted_text(), "The scene has not run a tick yet, so it has no schedule.");
        } else if (model.state.simulation->scheduler().system_count() == 0) {
            ImGui::TextColored(theme::muted_text(), "This scene registers no systems.");
        } else {
            const ScheduleView view = build_schedule_view(model.state.simulation->scheduler(),
                                                          model.state.simulation->world(),
                                                          &model.state.simulation->reflection());
            ImGui::PushStyleColor(ImGuiCol_Text, theme::muted_text());
            ImGui::TextWrapped("%zu systems in %zu stages. Systems of one stage run in parallel; stages run in order. "
                               "Hover or click a system to follow its edges.",
                               view.systems.size(), view.stages.size());
            ImGui::PopStyleColor();
            ImGui::TextColored(theme::accent(), "component conflict");
            ImGui::SameLine();
            ImGui::TextColored(resource_color(), "resource conflict");
            ImGui::SameLine();
            ImGui::TextColored(theme::muted_text(), "bright edge forces a stage, dim edge is implied");
            draw_graph(view);
            draw_conflict_table(view);
        }
    }
    ImGui::End();
}

}
