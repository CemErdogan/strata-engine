#include "archetype_browser_panel.h"

#include <imgui.h>

#include <string>
#include <vector>

#include "strata/core/chunk_allocator.h"
#include "strata/ecs/archetype_stats.h"
#include "theme.h"

namespace strata::studio {
namespace {

std::string join_components(const EditorModel& model, const ecs::ArchetypeStats& stats) {
    if (stats.component_ids.empty()) {
        return "(no components)";
    }
    std::string text;
    for (const ecs::ComponentId id : stats.component_ids) {
        if (!text.empty()) {
            text += ", ";
        }
        text += component_label(model, id);
    }
    return text;
}

}

void ArchetypeBrowserPanel::draw(bool* open, const EditorModel& model) {
    if (ImGui::Begin("Archetype Browser", open)) {
        if (!model.state.simulation) {
            ImGui::PushStyleColor(ImGuiCol_Text, theme::muted_text());
            ImGui::TextWrapped("The scene has not run a tick yet, so it has no archetypes.");
            ImGui::PopStyleColor();
        } else {
            const std::vector<ecs::ArchetypeStats> all = model.state.simulation->world().all_archetype_stats();
            std::size_t entities = 0;
            std::size_t chunks = 0;
            for (const ecs::ArchetypeStats& stats : all) {
                entities += stats.entity_count;
                chunks += stats.chunk_count;
            }
            ImGui::TextColored(theme::muted_text(), "%zu %s   %zu entities   %zu chunks (%zu KiB)",
                               all.size(), all.size() == 1 ? "archetype" : "archetypes", entities, chunks, chunks * core::chunk_size_bytes / 1024);
            constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                              ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY |
                                              ImGuiTableFlags_NoSavedSettings;
            if (ImGui::BeginTable("##archetypes", 6, flags)) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthStretch, 0.4F);
                ImGui::TableSetupColumn("Components", ImGuiTableColumnFlags_WidthStretch, 4.0F);
                ImGui::TableSetupColumn("Entities", ImGuiTableColumnFlags_WidthStretch, 0.9F);
                ImGui::TableSetupColumn("Chunks", ImGuiTableColumnFlags_WidthStretch, 0.8F);
                ImGui::TableSetupColumn("Fill", ImGuiTableColumnFlags_WidthStretch, 0.8F);
                ImGui::TableSetupColumn("Bytes/entity", ImGuiTableColumnFlags_WidthStretch, 1.1F);
                ImGui::TableHeadersRow();
                for (const ecs::ArchetypeStats& stats : all) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::Text("%u", stats.index);
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextWrapped("%s", join_components(model, stats).c_str());
                    ImGui::TableSetColumnIndex(2);
                    ImGui::Text("%zu", stats.entity_count);
                    ImGui::TableSetColumnIndex(3);
                    ImGui::Text("%u", stats.chunk_count);
                    ImGui::TableSetColumnIndex(4);
                    if (stats.chunk_count == 0) {
                        ImGui::TextDisabled("-");
                    } else {
                        ImGui::Text("%.1f%%", stats.fill_ratio * 100.0);
                    }
                    ImGui::TableSetColumnIndex(5);
                    ImGui::Text("%u", stats.bytes_per_entity);
                }
                ImGui::EndTable();
            }
        }
    }
    ImGui::End();
}

}
