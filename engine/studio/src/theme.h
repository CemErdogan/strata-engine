#pragma once

#include <imgui.h>

#include <cstddef>
#include <string>

#include "strata/core/log_buffer.h"
#include "strata/studio/editor_look.h"

namespace strata::studio::theme {

inline constexpr float font_pixel_size = 16.0F;
inline constexpr float headline_font_pixel_size = 23.0F;
inline constexpr float small_font_pixel_size = 13.0F;
inline constexpr float stock_font_pixel_size = 13.0F;
inline constexpr float stock_headline_font_pixel_size = 26.0F;

ImVec4 accent();
ImVec4 muted_text();
ImVec4 severity_color(core::LogSeverity severity);
ImVec4 plot_frame_color();
ImVec4 plot_tick_color();
ImVec4 plot_line_color();
ImVec4 series_color(std::size_t index);

bool load_fonts(const std::string& path, EditorLook look);
void apply(EditorLook look);

}
