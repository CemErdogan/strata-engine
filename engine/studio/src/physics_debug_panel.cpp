#include "physics_debug_panel.h"

#include <imgui.h>

#include "panel_widgets.h"
#include "theme.h"

namespace strata::studio {
namespace {

constexpr ImU32 cell_swatch = IM_COL32(70, 130, 190, 255);
constexpr ImU32 bounds_swatch = IM_COL32(120, 214, 132, 255);
constexpr ImU32 contact_swatch = IM_COL32(255, 84, 64, 255);
constexpr ImU32 velocity_swatch = IM_COL32(96, 214, 255, 255);
constexpr float swatch_size = 10.0F;

void toggle_item(const char* label, const char* detail, ImU32 swatch, bool* value) {
    const float item_width = swatch_size + 8.0F + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x +
                             ImGui::CalcTextSize(label).x;
    if (ImGui::GetCursorPosX() > ImGui::GetStyle().WindowPadding.x &&
        ImGui::GetContentRegionAvail().x < item_width + 24.0F) {
        ImGui::NewLine();
    }
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float offset = (ImGui::GetFrameHeight() - swatch_size) * 0.5F;
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(origin.x, origin.y + offset),
                                              ImVec2(origin.x + swatch_size, origin.y + offset + swatch_size), swatch, 2.0F);
    ImGui::Dummy(ImVec2(swatch_size, ImGui::GetFrameHeight()));
    ImGui::SameLine(0.0F, 8.0F);
    ImGui::Checkbox(label, value);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", detail);
    }
    ImGui::SameLine(0.0F, 24.0F);
}

void readout_cell(int first_column, const char* name, unsigned long long value) {
    ImGui::TableSetColumnIndex(first_column);
    ImGui::TextColored(theme::muted_text(), "%s", name);
    ImGui::TableSetColumnIndex(first_column + 1);
    ImGui::Text("%llu", value);
}

}

void PhysicsDebugPanel::draw(bool* open, const PhysicsDebugView& view) {
    if (ImGui::Begin("Physics Debug", open)) {
        toggle_item("Grid cells", "occupied broadphase cells", cell_swatch, &toggles_.grid_cells);
        toggle_item("Bounding boxes", "axis-aligned, static in grey", bounds_swatch, &toggles_.bounds);
        toggle_item("Contacts", "point, normal, impulse as length", contact_swatch, &toggles_.contacts);
        toggle_item("Velocities", "arrow is 0.12 s of travel", velocity_swatch, &toggles_.velocities);
        ImGui::NewLine();
        hint_text("Hover a toggle for what it draws in the Viewport.");
        ImGui::Spacing();
        if (!view.counts.available) {
            hint_text("The current scene has no physics frame. Start the rubble scene from the Scene Launcher to see "
                      "bodies and contacts.");
        } else {
            constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                              ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings;
            if (ImGui::BeginTable("##physics_readout", 4, flags)) {
                ImGui::TableSetupColumn("Quantity", ImGuiTableColumnFlags_WidthStretch, 1.3F);
                ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 1.0F);
                ImGui::TableSetupColumn("Quantity ", ImGuiTableColumnFlags_WidthStretch, 1.3F);
                ImGui::TableSetupColumn("Value ", ImGuiTableColumnFlags_WidthStretch, 1.0F);
                ImGui::TableHeadersRow();
                ImGui::TableNextRow();
                readout_cell(0, "Bodies", view.counts.body_count);
                readout_cell(2, "Dynamic bodies", view.counts.dynamic_body_count);
                ImGui::TableNextRow();
                readout_cell(0, "Contacts", view.counts.contact_count);
                readout_cell(2, "Occupied cells", view.counts.occupied_cells);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextColored(theme::muted_text(), "Largest normal impulse");
                ImGui::TableSetColumnIndex(1);
                ImGui::Text("%.2f mass x length/s", static_cast<double>(view.counts.max_normal_impulse));
                ImGui::EndTable();
            }
        }
    }
    ImGui::End();
}

}
