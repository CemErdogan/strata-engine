#include "theme.h"

#include <imgui-SFML.h>
#include <implot.h>

namespace strata::studio::theme {
namespace {

constexpr ImVec4 rgb(int red, int green, int blue, float alpha = 1.0F) {
    return ImVec4(static_cast<float>(red) / 255.0F, static_cast<float>(green) / 255.0F,
                  static_cast<float>(blue) / 255.0F, alpha);
}

constexpr ImVec4 ink = rgb(15, 17, 22);
constexpr ImVec4 canvas = rgb(21, 24, 30);
constexpr ImVec4 panel = rgb(28, 32, 40);
constexpr ImVec4 raised = rgb(38, 43, 53);
constexpr ImVec4 raised_hover = rgb(48, 55, 68);
constexpr ImVec4 edge = rgb(46, 52, 64);
constexpr ImVec4 text = rgb(226, 231, 238);
constexpr ImVec4 text_muted = rgb(139, 149, 164);
constexpr ImVec4 teal = rgb(52, 190, 176);
constexpr ImVec4 teal_hover = rgb(78, 212, 198);
constexpr ImVec4 teal_active = rgb(35, 150, 138);
constexpr ImVec4 teal_dim = rgb(52, 190, 176, 0.22F);
constexpr ImVec4 amber = rgb(232, 168, 56);
constexpr ImVec4 coral = rgb(232, 91, 84);

void apply_colors(ImGuiStyle& style) {
    ImVec4* colors = style.Colors;
    colors[ImGuiCol_Text] = text;
    colors[ImGuiCol_TextDisabled] = text_muted;
    colors[ImGuiCol_WindowBg] = panel;
    colors[ImGuiCol_ChildBg] = rgb(0, 0, 0, 0.0F);
    colors[ImGuiCol_PopupBg] = rgb(32, 37, 46, 0.98F);
    colors[ImGuiCol_Border] = edge;
    colors[ImGuiCol_BorderShadow] = rgb(0, 0, 0, 0.0F);
    colors[ImGuiCol_FrameBg] = canvas;
    colors[ImGuiCol_FrameBgHovered] = raised;
    colors[ImGuiCol_FrameBgActive] = raised_hover;
    colors[ImGuiCol_TitleBg] = ink;
    colors[ImGuiCol_TitleBgActive] = ink;
    colors[ImGuiCol_TitleBgCollapsed] = ink;
    colors[ImGuiCol_MenuBarBg] = ink;
    colors[ImGuiCol_ScrollbarBg] = rgb(0, 0, 0, 0.0F);
    colors[ImGuiCol_ScrollbarGrab] = raised_hover;
    colors[ImGuiCol_ScrollbarGrabHovered] = rgb(66, 75, 92);
    colors[ImGuiCol_ScrollbarGrabActive] = teal_active;
    colors[ImGuiCol_CheckMark] = teal;
    colors[ImGuiCol_SliderGrab] = teal;
    colors[ImGuiCol_SliderGrabActive] = teal_hover;
    colors[ImGuiCol_Button] = raised;
    colors[ImGuiCol_ButtonHovered] = raised_hover;
    colors[ImGuiCol_ButtonActive] = teal_active;
    colors[ImGuiCol_Header] = teal_dim;
    colors[ImGuiCol_HeaderHovered] = rgb(52, 190, 176, 0.35F);
    colors[ImGuiCol_HeaderActive] = rgb(52, 190, 176, 0.50F);
    colors[ImGuiCol_Separator] = edge;
    colors[ImGuiCol_SeparatorHovered] = teal;
    colors[ImGuiCol_SeparatorActive] = teal_hover;
    colors[ImGuiCol_ResizeGrip] = rgb(0, 0, 0, 0.0F);
    colors[ImGuiCol_ResizeGripHovered] = teal;
    colors[ImGuiCol_ResizeGripActive] = teal_hover;
    colors[ImGuiCol_Tab] = ink;
    colors[ImGuiCol_TabHovered] = rgb(52, 190, 176, 0.45F);
    colors[ImGuiCol_TabSelected] = panel;
    colors[ImGuiCol_TabSelectedOverline] = teal;
    colors[ImGuiCol_TabDimmed] = ink;
    colors[ImGuiCol_TabDimmedSelected] = panel;
    colors[ImGuiCol_TabDimmedSelectedOverline] = text_muted;
    colors[ImGuiCol_DockingPreview] = rgb(52, 190, 176, 0.35F);
    colors[ImGuiCol_DockingEmptyBg] = ink;
    colors[ImGuiCol_PlotLines] = teal;
    colors[ImGuiCol_PlotLinesHovered] = teal_hover;
    colors[ImGuiCol_PlotHistogram] = amber;
    colors[ImGuiCol_PlotHistogramHovered] = rgb(245, 190, 90);
    colors[ImGuiCol_TableHeaderBg] = ink;
    colors[ImGuiCol_TableBorderStrong] = edge;
    colors[ImGuiCol_TableBorderLight] = rgb(36, 41, 51);
    colors[ImGuiCol_TableRowBg] = rgb(0, 0, 0, 0.0F);
    colors[ImGuiCol_TableRowBgAlt] = rgb(255, 255, 255, 0.025F);
    colors[ImGuiCol_TextSelectedBg] = rgb(52, 190, 176, 0.35F);
    colors[ImGuiCol_DragDropTarget] = amber;
    colors[ImGuiCol_NavCursor] = teal;
    colors[ImGuiCol_NavWindowingHighlight] = rgb(255, 255, 255, 0.7F);
    colors[ImGuiCol_NavWindowingDimBg] = rgb(0, 0, 0, 0.5F);
    colors[ImGuiCol_ModalWindowDimBg] = rgb(0, 0, 0, 0.55F);
}

void apply_metrics(ImGuiStyle& style) {
    style.WindowPadding = ImVec2(12.0F, 10.0F);
    style.FramePadding = ImVec2(10.0F, 5.0F);
    style.CellPadding = ImVec2(8.0F, 4.0F);
    style.ItemSpacing = ImVec2(10.0F, 7.0F);
    style.ItemInnerSpacing = ImVec2(6.0F, 6.0F);
    style.IndentSpacing = 18.0F;
    style.ScrollbarSize = 12.0F;
    style.GrabMinSize = 10.0F;
    style.WindowBorderSize = 1.0F;
    style.ChildBorderSize = 1.0F;
    style.PopupBorderSize = 1.0F;
    style.FrameBorderSize = 0.0F;
    style.TabBorderSize = 0.0F;
    style.TabBarBorderSize = 1.0F;
    style.WindowRounding = 0.0F;
    style.ChildRounding = 4.0F;
    style.FrameRounding = 5.0F;
    style.PopupRounding = 6.0F;
    style.ScrollbarRounding = 6.0F;
    style.GrabRounding = 4.0F;
    style.TabRounding = 5.0F;
    style.DockingSeparatorSize = 3.0F;
    style.WindowMenuButtonPosition = ImGuiDir_None;
    style.WindowTitleAlign = ImVec2(0.0F, 0.5F);
}

void apply_plot_style() {
    ImPlotStyle& style = ImPlot::GetStyle();
    style.Colors[ImPlotCol_FrameBg] = rgb(0, 0, 0, 0.0F);
    style.Colors[ImPlotCol_PlotBg] = canvas;
    style.Colors[ImPlotCol_PlotBorder] = edge;
    style.Colors[ImPlotCol_LegendBg] = panel;
    style.Colors[ImPlotCol_LegendBorder] = edge;
    style.Colors[ImPlotCol_TitleText] = text;
    style.Colors[ImPlotCol_InlayText] = text_muted;
    style.Colors[ImPlotCol_AxisText] = text_muted;
    style.Colors[ImPlotCol_AxisGrid] = rgb(139, 149, 164, 0.18F);
    style.Colors[ImPlotCol_AxisTick] = rgb(139, 149, 164, 0.35F);
    style.PlotPadding = ImVec2(10.0F, 8.0F);
    style.PlotBorderSize = 1.0F;
}

}

ImVec4 accent() {
    return ImGui::GetStyleColorVec4(ImGuiCol_CheckMark);
}

ImVec4 muted_text() {
    return ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
}

ImVec4 severity_color(core::LogSeverity severity) {
    switch (severity) {
    case core::LogSeverity::trace:
        return rgb(98, 108, 124);
    case core::LogSeverity::debug:
        return rgb(120, 160, 220);
    case core::LogSeverity::info:
        return accent();
    case core::LogSeverity::warn:
        return plot_frame_color();
    case core::LogSeverity::error:
        return coral;
    }
    return ImGui::GetStyleColorVec4(ImGuiCol_Text);
}

ImVec4 plot_frame_color() {
    return ImGui::GetStyleColorVec4(ImGuiCol_PlotHistogram);
}

ImVec4 plot_tick_color() {
    return ImGui::GetStyleColorVec4(ImGuiCol_PlotLines);
}

ImVec4 plot_line_color() {
    return ImGui::GetStyleColorVec4(ImGuiCol_PlotLines);
}

ImVec4 series_color(std::size_t index) {
    constexpr ImVec4 palette[] = {rgb(217, 95, 2), rgb(117, 112, 179), rgb(27, 158, 117), rgb(231, 41, 138)};
    return palette[index % (sizeof(palette) / sizeof(palette[0]))];
}

namespace {

bool load_project_fonts(const std::string& path) {
    ImGuiIO& io = ImGui::GetIO();
    ImFont* font = io.Fonts->AddFontFromFileTTF(path.c_str(), font_pixel_size);
    if (font == nullptr) {
        return false;
    }
    io.FontDefault = font;
    return io.Fonts->AddFontFromFileTTF(path.c_str(), headline_font_pixel_size) != nullptr &&
           io.Fonts->AddFontFromFileTTF(path.c_str(), small_font_pixel_size) != nullptr;
}

ImFont* add_stock_font(float pixel_size) {
    ImFontConfig config;
    config.SizePixels = pixel_size;
    config.OversampleH = 1;
    config.OversampleV = 1;
    config.PixelSnapH = true;
    return ImGui::GetIO().Fonts->AddFontDefaultBitmap(&config);
}

bool load_stock_fonts() {
    ImFont* font = add_stock_font(stock_font_pixel_size);
    if (font == nullptr) {
        return false;
    }
    ImGui::GetIO().FontDefault = font;
    return add_stock_font(stock_headline_font_pixel_size) != nullptr &&
           add_stock_font(stock_font_pixel_size) != nullptr;
}

}

bool load_fonts(const std::string& path, EditorLook look) {
    const bool loaded = look == EditorLook::strata ? load_project_fonts(path) : load_stock_fonts();
    return loaded && ImGui::SFML::UpdateFontTexture();
}

void apply(EditorLook look) {
    ImGuiStyle& style = ImGui::GetStyle();
    if (look == EditorLook::imgui_dark) {
        ImGui::StyleColorsDark(&style);
        return;
    }
    if (look == EditorLook::imgui_classic) {
        ImGui::StyleColorsClassic(&style);
        return;
    }
    apply_metrics(style);
    apply_colors(style);
    apply_plot_style();
}

}
