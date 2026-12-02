#include "imgui_setup.h"

#include <imgui.h>
#include <implot.h>

#include "asset_paths.h"
#include "theme.h"

namespace strata::studio {

bool configure_imgui(const char* ini_path, EditorLook look) {
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = ini_path;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigFlags &= ~ImGuiConfigFlags_ViewportsEnable;
    io.ConfigDockingTransparentPayload = false;
    ImPlot::CreateContext();
    theme::apply(look);
    return theme::load_fonts(font_path(), look);
}

void destroy_plot_context() {
    ImPlot::DestroyContext();
}

}
