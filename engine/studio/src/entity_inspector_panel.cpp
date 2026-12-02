#include "entity_inspector_panel.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

#include "strata/sim/input_frame.h"
#include "panel_widgets.h"
#include "theme.h"

namespace strata::studio {
namespace {

void draw_hint(const char* text) {
    hint_text(text);
}

bool edit_field_bits(const char* id, ecs::FieldType type, std::uint64_t& bits) {
    ImGui::SetNextItemWidth(-1.0F);
    constexpr ImGuiInputTextFlags text_flags = ImGuiInputTextFlags_EnterReturnsTrue;
    switch (type) {
    case ecs::FieldType::f32: {
        float value = 0.0F;
        std::memcpy(&value, &bits, sizeof(value));
        const float speed = std::max(0.01F, std::abs(value) * 0.005F);
        const bool changed = ImGui::DragFloat(id, &value, speed, 0.0F, 0.0F, "%.3f");
        std::memcpy(&bits, &value, sizeof(value));
        return changed;
    }
    case ecs::FieldType::u8: {
        std::uint8_t value = 0;
        std::memcpy(&value, &bits, sizeof(value));
        const bool changed = ImGui::InputScalar(id, ImGuiDataType_U8, &value, nullptr, nullptr, "%u", text_flags);
        bits = value;
        return changed;
    }
    case ecs::FieldType::u32: {
        std::uint32_t value = 0;
        std::memcpy(&value, &bits, sizeof(value));
        const bool changed = ImGui::InputScalar(id, ImGuiDataType_U32, &value, nullptr, nullptr, "%u", text_flags);
        bits = value;
        return changed;
    }
    case ecs::FieldType::u64: {
        std::uint64_t value = bits;
        const bool changed = ImGui::InputScalar(id, ImGuiDataType_U64, &value, nullptr, nullptr, "%llu", text_flags);
        bits = value;
        return changed;
    }
    case ecs::FieldType::i32: {
        std::int32_t value = 0;
        std::memcpy(&value, &bits, sizeof(value));
        const bool changed = ImGui::InputScalar(id, ImGuiDataType_S32, &value, nullptr, nullptr, "%d", text_flags);
        bits = static_cast<std::uint32_t>(value);
        return changed;
    }
    }
    return false;
}

}

void EntityInspectorPanel::draw_component(EditorModel& model, ecs::ComponentId component,
                                          const ecs::ComponentReflection& reflection) {
    const std::string title(reflection.name);
    if (reflection.fields.empty()) {
        ImGui::TextColored(theme::muted_text(), "%s  (tag, no data)", title.c_str());
        return;
    }
    if (!ImGui::CollapsingHeader(title.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                      ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings;
    const std::string table_id = "##fields_" + title;
    if (!ImGui::BeginTable(table_id.c_str(), 3, flags)) {
        return;
    }
    ImGui::TableSetupColumn("field", ImGuiTableColumnFlags_WidthStretch, 1.5F);
    ImGui::TableSetupColumn("type", ImGuiTableColumnFlags_WidthStretch, 0.6F);
    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 2.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0F, 3.0F));
    sim::SceneState& state = model.state;
    const ecs::World& world = state.simulation->world();
    const void* current = world.get_bytes(model.selected, component);
    for (std::size_t index = 0; index < reflection.fields.size(); ++index) {
        const ecs::FieldInfo& field = reflection.fields[index];
        sim::ComponentEdit key{model.selected, component, field.offset, field.type, 0};
        std::uint64_t bits = ecs::read_field_bits(current, field);
        const auto pending = sim::pending_edit_for(state, key);
        if (pending) {
            bits = pending->bits;
        }
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        if (pending) {
            ImGui::TextColored(theme::accent(), "%s", std::string(field.name).c_str());
        } else {
            ImGui::TextUnformatted(std::string(field.name).c_str());
        }
        ImGui::TableSetColumnIndex(1);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(theme::muted_text(), "%s", std::string(ecs::field_type_name(field.type)).c_str());
        ImGui::TableSetColumnIndex(2);
        const std::string id = "##" + title + std::to_string(index);
        if (edit_field_bits(id.c_str(), field.type, bits)) {
            key.bits = bits;
            sim::queue_component_edit(state, key);
        }
    }
    ImGui::PopStyleVar();
    ImGui::EndTable();
}

void EntityInspectorPanel::draw_components(EditorModel& model) {
    const ecs::World& world = model.state.simulation->world();
    const ecs::EntityRecord& record = world.entity_table().record(model.selected.index);
    ImGui::TextColored(theme::muted_text(), "archetype %u   chunk %u   row %u", record.archetype, record.chunk,
                       record.row);
    if (!model.state.pending_input.edits.empty()) {
        ImGui::TextColored(theme::accent(), "%zu edit(s) queued, applied at the start of the next tick",
                           model.state.pending_input.edits.size());
    }
    ImGui::Spacing();
    const std::size_t component_count = world.components().count();
    for (ecs::ComponentId id = 0; id < component_count; ++id) {
        if (!world.has_id(model.selected, id)) {
            continue;
        }
        if (const ecs::ComponentReflection* reflection = model.state.simulation->reflection().find(id)) {
            draw_component(model, id, *reflection);
        } else {
            ImGui::TextColored(theme::muted_text(), "%s  (not reflected)", component_label(model, id).c_str());
        }
    }
}

void EntityInspectorPanel::draw_selection_picker(EditorModel& model) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::muted_text(), "Entity index");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90.0F);
    ImGui::InputScalar("##entity_index", ImGuiDataType_U32, &index_field_, nullptr, nullptr, "%u",
                       ImGuiInputTextFlags_CharsDecimal);
    ImGui::SameLine();
    if (ImGui::Button("Select")) {
        const auto records = model.state.simulation->world().entity_table().records();
        if (index_field_ < records.size() && records[index_field_].archetype != ecs::dead_archetype) {
            model.selected = ecs::Entity{index_field_, records[index_field_].generation};
        }
    }
    ImGui::Separator();
}

void EntityInspectorPanel::draw(bool* open, EditorModel& model) {
    if (ImGui::Begin("Entity Inspector", open)) {
        if (!model.state.simulation) {
            draw_hint("The scene has not run a tick yet, so it has no entities.");
        } else {
            draw_selection_picker(model);
            if (model.selected.is_null()) {
                draw_hint("No entity selected. Click one in the Viewport or enter an index.");
            } else if (!model.state.simulation->world().alive(model.selected)) {
                ImGui::TextColored(theme::severity_color(core::LogSeverity::error),
                                   "Entity %u (generation %u) no longer exists.", model.selected.index,
                                   model.selected.generation);
                if (ImGui::Button("Clear selection")) {
                    model.selected = ecs::null_entity;
                }
            } else {
                ImGui::Text("Entity %u", model.selected.index);
                ImGui::SameLine();
                ImGui::TextColored(theme::muted_text(), "generation %u", model.selected.generation);
                draw_components(model);
            }
        }
    }
    ImGui::End();
}

}
