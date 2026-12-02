#include "scene_launcher_panel.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "panel_widgets.h"
#include "theme.h"

namespace strata::studio {

void SceneLauncherPanel::mirror_model(const EditorModel& model) {
    draft_scene_ = model.scene_index;
    draft_seed_ = model.seed;
    draft_entities_ = model.requested_entities;
    draft_parameters_ = model.scene_parameters;
}

void SceneLauncherPanel::select_draft_scene(std::size_t index) {
    draft_scene_ = index;
    draft_parameters_ = sim::default_parameter_values((*catalog_)[index]);
    draft_entities_ = 0;
    dirty_ = true;
}

void SceneLauncherPanel::draw_scene_table() {
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                      ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings;
    if (!ImGui::BeginTable("##scenes", 3, flags)) {
        return;
    }
    ImGui::TableSetupColumn("Scene", ImGuiTableColumnFlags_WidthStretch, 1.4F);
    ImGui::TableSetupColumn("Entities", ImGuiTableColumnFlags_WidthStretch, 1.0F);
    ImGui::TableSetupColumn("Params", ImGuiTableColumnFlags_WidthStretch, 0.8F);
    ImGui::TableHeadersRow();
    const auto scenes = catalog_->scenes();
    for (std::size_t index = 0; index < scenes.size(); ++index) {
        const sim::SceneDefinition& scene = scenes[index];
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        const std::string name(scene.name);
        if (ImGui::Selectable(name.c_str(), index == draft_scene_, ImGuiSelectableFlags_SpanAllColumns)) {
            if (index != draft_scene_) {
                select_draft_scene(index);
            }
        }
        ImGui::TableSetColumnIndex(1);
        ImGui::Text("%u", scene.default_entity_count);
        ImGui::TableSetColumnIndex(2);
        ImGui::Text("%zu", scene.parameters.size());
    }
    ImGui::EndTable();
}

void SceneLauncherPanel::draw_parameters() {
    const sim::SceneDefinition& scene = (*catalog_)[draft_scene_];
    if (draft_parameters_.size() != scene.parameters.size()) {
        draft_parameters_ = sim::default_parameter_values(scene);
    }
    for (std::size_t index = 0; index < scene.parameters.size(); ++index) {
        const sim::SceneParameter& parameter = scene.parameters[index];
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(theme::muted_text(), "%s", std::string(parameter.name).c_str());
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(-1.0F);
        const std::string id = "##param" + std::to_string(index);
        if (parameter.kind == sim::ParameterKind::integer) {
            int value = static_cast<int>(draft_parameters_[index]);
            const float step = std::max(1.0F, static_cast<float>(parameter.max_value - parameter.min_value) / 200.0F);
            if (ImGui::DragInt(id.c_str(), &value, step, static_cast<int>(parameter.min_value),
                               static_cast<int>(parameter.max_value), "%d", ImGuiSliderFlags_AlwaysClamp)) {
                draft_parameters_[index] = static_cast<double>(value);
                dirty_ = true;
            }
        } else {
            float value = static_cast<float>(draft_parameters_[index]);
            const float step = static_cast<float>(parameter.max_value - parameter.min_value) / 400.0F;
            if (ImGui::DragFloat(id.c_str(), &value, step, static_cast<float>(parameter.min_value),
                                 static_cast<float>(parameter.max_value), "%.3f", ImGuiSliderFlags_AlwaysClamp)) {
                draft_parameters_[index] = static_cast<double>(value);
                dirty_ = true;
            }
        }
    }
}

void SceneLauncherPanel::draw(bool* open, EditorModel& model) {
    catalog_ = model.catalog;
    if (ImGui::Begin("Scene Launcher", open)) {
        if (!dirty_) {
            mirror_model(model);
        }
        draw_scene_table();
        ImGui::Spacing();
        if (ImGui::Button("Start scene")) {
            start_scene(model, draft_scene_, draft_seed_, draft_entities_, draft_parameters_);
            dirty_ = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Reset values")) {
            select_draft_scene(draft_scene_);
        }
        muted_line(dirty_ ? "edited" : "in sync");
        ImGui::Spacing();
        const sim::SceneDefinition& scene = (*catalog_)[draft_scene_];
        constexpr ImGuiTableFlags flags = ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings;
        if (ImGui::BeginTable("##launch_fields", 2, flags)) {
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0F, 3.0F));
            ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch, 1.4F);
            ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 1.3F);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(theme::muted_text(), "seed");
            ImGui::TableSetColumnIndex(1);
            ImGui::SetNextItemWidth(-1.0F);
            if (ImGui::InputScalar("##launch_seed", ImGuiDataType_U64, &draft_seed_, nullptr, nullptr, "%llu",
                                   ImGuiInputTextFlags_CharsDecimal)) {
                dirty_ = true;
            }
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(theme::muted_text(), "entities");
            ImGui::TableSetColumnIndex(1);
            ImGui::SetNextItemWidth(-1.0F);
            if (ImGui::InputScalar("##launch_entities", ImGuiDataType_U32, &draft_entities_, nullptr, nullptr, "%u",
                                   ImGuiInputTextFlags_CharsDecimal)) {
                dirty_ = true;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("0 uses the scene default of %u entities", scene.default_entity_count);
            }
            draw_parameters();
            ImGui::PopStyleVar();
            ImGui::EndTable();
        }
    }
    ImGui::End();
}

}
