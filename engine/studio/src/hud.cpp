#include "strata/studio/hud.h"

#include <imgui.h>

#include <algorithm>

namespace strata::studio {
namespace {

constexpr float default_card_width = 220.0F;
constexpr float meter_height = 8.0F;

ImVec4 to_imgui(const HudColor& color) {
    return ImVec4(color.r, color.g, color.b, color.a);
}

ImGuiID size_key(const char* suffix) {
    return ImGui::GetID(suffix);
}

}

bool hud_begin_card(const ScreenRect& viewport, const char* id, const HudPlacement& placement, const HudPaint& paint) {
    ImGui::PushID(id);
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID width_key = size_key("measured_width");
    const ImGuiID height_key = size_key("measured_height");
    const float fixed_width = placement.width > 0.0F ? placement.width : 0.0F;
    const float known_width = fixed_width > 0.0F ? fixed_width : storage->GetFloat(width_key, default_card_width);
    const float known_height = storage->GetFloat(height_key, 80.0F);
    const float free_x = std::max(0.0F, viewport.width - 2.0F * placement.margin - known_width);
    const float free_y = std::max(0.0F, viewport.height - 2.0F * placement.margin - known_height);
    const float x = viewport.x + placement.margin + placement.pivot_x * free_x;
    const float y = viewport.y + placement.margin + placement.pivot_y * free_y + placement.offset_y;
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, to_imgui(paint.background));
    ImGui::PushStyleColor(ImGuiCol_Border, to_imgui(paint.border));
    ImGui::PushStyleColor(ImGuiCol_Text, to_imgui(paint.text));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, paint.rounding);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(paint.padding, paint.padding * 0.8F));
    ImGuiChildFlags child_flags = ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_AutoResizeY;
    if (fixed_width <= 0.0F) {
        child_flags |= ImGuiChildFlags_AutoResizeX;
    }
    constexpr ImGuiWindowFlags window_flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                              ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav;
    const bool open = ImGui::BeginChild("##hud_card", ImVec2(fixed_width, 0.0F), child_flags, window_flags);
    if (open) {
        const ImVec2 size = ImGui::GetWindowSize();
        storage->SetFloat(width_key, size.x);
        storage->SetFloat(height_key, size.y);
    }
    return open;
}

void hud_end_card() {
    ImGui::EndChild();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(3);
    ImGui::PopID();
}

void hud_title(const HudPaint& paint, const char* text) {
    ImGui::TextColored(to_imgui(paint.accent), "%s", text);
    ImGui::Spacing();
}

void hud_text(const HudPaint& paint, const char* text) {
    ImGui::TextColored(to_imgui(paint.text), "%s", text);
}

void hud_value_row(const HudPaint& paint, const char* label, const char* value) {
    ImGui::TextColored(to_imgui(paint.muted), "%s", label);
    const float value_width = ImGui::CalcTextSize(value).x;
    ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 12.0F, ImGui::GetWindowContentRegionMax().x - value_width));
    ImGui::TextColored(to_imgui(paint.text), "%s", value);
}

void hud_tinted_row(const HudPaint& paint, const char* label, const char* value, const HudColor& tint) {
    ImGui::TextColored(to_imgui(paint.muted), "%s", label);
    const float value_width = ImGui::CalcTextSize(value).x;
    ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 12.0F, ImGui::GetWindowContentRegionMax().x - value_width));
    ImGui::TextColored(to_imgui(tint), "%s", value);
}

void hud_swatch_row(const HudPaint& paint, const HudColor& swatch, bool square, const char* label, const char* value) {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float line = ImGui::GetTextLineHeight();
    const float size = line * 0.6F;
    const float top = origin.y + (line - size) * 0.5F;
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    const ImU32 color = ImGui::GetColorU32(to_imgui(swatch));
    if (square) {
        draw_list->AddRectFilled(ImVec2(origin.x, top), ImVec2(origin.x + size, top + size), color);
    } else {
        draw_list->AddCircleFilled(ImVec2(origin.x + size * 0.5F, top + size * 0.5F), size * 0.5F, color);
    }
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + size + 8.0F);
    hud_value_row(paint, label, value);
}

void hud_meter(const HudPaint& paint, const char* label, float fraction, const char* value_text) {
    hud_value_row(paint, label, value_text);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float width = std::max(24.0F, ImGui::GetContentRegionAvail().x);
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    const float clamped = std::clamp(fraction, 0.0F, 1.0F);
    const ImVec2 end(origin.x + width, origin.y + meter_height);
    draw_list->AddRectFilled(origin, end, ImGui::GetColorU32(ImVec4(1.0F, 1.0F, 1.0F, 0.10F)));
    draw_list->AddRectFilled(origin, ImVec2(origin.x + width * clamped, origin.y + meter_height),
                             ImGui::GetColorU32(to_imgui(paint.accent)));
    ImGui::Dummy(ImVec2(width, meter_height + 4.0F));
}

namespace {

constexpr float slider_label_width = 74.0F;
constexpr float bars_height = 18.0F;
constexpr float label_padding = 4.0F;

}

bool hud_slider_u32(const HudPaint& paint, const char* label, std::uint32_t* value, std::uint32_t minimum,
                    std::uint32_t maximum, const char* format) {
    ImGui::PushID(label);
    ImGui::TextColored(to_imgui(paint.muted), "%s", label);
    ImGui::SameLine(slider_label_width);
    ImGui::SetNextItemWidth(std::max(40.0F, ImGui::GetContentRegionAvail().x));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(1.0F, 1.0F, 1.0F, 0.10F));
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, to_imgui(paint.accent));
    const bool changed = ImGui::SliderScalar("##slider", ImGuiDataType_U32, value, &minimum, &maximum, format);
    ImGui::PopStyleColor(2);
    ImGui::PopID();
    return changed;
}

bool hud_slider_percent(const HudPaint& paint, const char* label, double* fraction, double maximum_fraction) {
    ImGui::PushID(label);
    ImGui::TextColored(to_imgui(paint.muted), "%s", label);
    ImGui::SameLine(slider_label_width);
    ImGui::SetNextItemWidth(std::max(40.0F, ImGui::GetContentRegionAvail().x));
    float percent = static_cast<float>(*fraction * 100.0);
    const float limit = static_cast<float>(maximum_fraction * 100.0);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(1.0F, 1.0F, 1.0F, 0.10F));
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, to_imgui(paint.accent));
    const bool changed = ImGui::SliderFloat("##slider", &percent, 0.0F, limit, "%.0f %%");
    ImGui::PopStyleColor(2);
    ImGui::PopID();
    if (changed) {
        *fraction = static_cast<double>(percent) / 100.0;
    }
    return changed;
}

bool hud_toggle(const HudPaint& paint, const char* label, bool* value) {
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(1.0F, 1.0F, 1.0F, 0.10F));
    ImGui::PushStyleColor(ImGuiCol_CheckMark, to_imgui(paint.accent));
    const bool changed = ImGui::Checkbox(label, value);
    ImGui::PopStyleColor(2);
    return changed;
}

bool hud_button(const HudPaint& paint, const char* label, const HudButton& button, ScreenRect* rect) {
    if (button.same_line) {
        ImGui::SameLine();
    }
    const ImVec4 accent = to_imgui(paint.accent);
    const ImVec4 idle = button.selected ? ImVec4(accent.x, accent.y, accent.z, 0.55F) : ImVec4(1.0F, 1.0F, 1.0F, 0.10F);
    ImGui::PushStyleColor(ImGuiCol_Button, idle);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(accent.x, accent.y, accent.z, 0.40F));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(accent.x, accent.y, accent.z, 0.70F));
    ImGui::BeginDisabled(!button.enabled);
    const bool pressed = ImGui::Button(label, ImVec2(button.width, 0.0F));
    ImGui::EndDisabled();
    ImGui::PopStyleColor(3);
    if (rect != nullptr) {
        const ImVec2 low = ImGui::GetItemRectMin();
        const ImVec2 high = ImGui::GetItemRectMax();
        *rect = ScreenRect{low.x, low.y, high.x - low.x, high.y - low.y};
    }
    return pressed && button.enabled;
}

void hud_bars(const HudPaint& paint, const char* label, const std::uint8_t* values, std::size_t count,
              float full_scale, const HudColor& tint) {
    ImGui::TextColored(to_imgui(paint.muted), "%s", label);
    ImGui::SameLine(slider_label_width);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float width = std::max(24.0F, ImGui::GetContentRegionAvail().x);
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    const ImVec2 end(origin.x + width, origin.y + bars_height);
    draw_list->AddRectFilled(origin, end, ImGui::GetColorU32(ImVec4(1.0F, 1.0F, 1.0F, 0.08F)));
    if (count > 0) {
        const float step = width / static_cast<float>(count);
        const ImU32 color = ImGui::GetColorU32(to_imgui(tint));
        for (std::size_t index = 0; index < count; ++index) {
            if (values[index] == 0) {
                continue;
            }
            const float fraction = std::clamp(static_cast<float>(values[index]) / full_scale, 0.08F, 1.0F);
            const float x = origin.x + static_cast<float>(index) * step;
            draw_list->AddRectFilled(ImVec2(x, end.y - bars_height * fraction),
                                     ImVec2(x + std::max(1.5F, step - 0.5F), end.y), color);
        }
    }
    ImGui::Dummy(ImVec2(width, bars_height + 4.0F));
}

void hud_label_at(ScreenPoint position, const char* text, const HudColor& color, float pivot_x, float scale) {
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    ImFont* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize() * scale;
    const ImVec2 extent = font->CalcTextSizeA(size, 10000.0F, 0.0F, text);
    const float left = position.x - extent.x * pivot_x;
    const ImVec2 box_min(left - label_padding, position.y - label_padding);
    const ImVec2 box_max(left + extent.x + label_padding, position.y + extent.y + label_padding);
    draw_list->AddRectFilled(box_min, box_max, IM_COL32(8, 8, 16, 170));
    draw_list->AddText(font, size, ImVec2(left, position.y), ImGui::GetColorU32(to_imgui(color)), text);
}

}

namespace strata::studio {
namespace {

constexpr float glyph_gap = 8.0F;
constexpr float hint_gap = 18.0F;
constexpr float hint_key_gap = 6.0F;
constexpr float hint_padding_x = 12.0F;
constexpr float hint_padding_y = 6.0F;

ImU32 packed(const HudColor& color) {
    return ImGui::GetColorU32(to_imgui(color));
}

ImFont* font_for(HudFont font) {
    const ImVector<ImFont*>& fonts = ImGui::GetIO().Fonts->Fonts;
    const int index = static_cast<int>(font);
    if (index < fonts.Size && fonts[index] != nullptr) {
        return fonts[index];
    }
    return ImGui::GetFont();
}

float legacy_size_of(ImFont* font) {
    return font->LegacySize > 0.0F ? font->LegacySize : ImGui::GetFontSize();
}

void draw_glyph(ImDrawList* draw_list, HudGlyph glyph, ImVec2 center, float size, ImU32 color) {
    const float half = size * 0.5F;
    switch (glyph) {
    case HudGlyph::circle:
        draw_list->AddCircleFilled(center, half, color);
        return;
    case HudGlyph::square:
        draw_list->AddRectFilled(ImVec2(center.x - half, center.y - half), ImVec2(center.x + half, center.y + half),
                                 color);
        return;
    case HudGlyph::diamond: {
        const ImVec2 points[] = {ImVec2(center.x + half * 1.15F, center.y), ImVec2(center.x - half * 0.2F, center.y + half * 0.62F),
                                 ImVec2(center.x - half * 1.15F, center.y), ImVec2(center.x - half * 0.2F, center.y - half * 0.62F)};
        draw_list->AddConvexPolyFilled(points, 4, color);
        return;
    }
    case HudGlyph::dart: {
        draw_list->AddCircleFilled(ImVec2(center.x - half * 0.45F, center.y), half * 0.6F, color);
        draw_list->AddTriangleFilled(ImVec2(center.x - half * 0.45F, center.y - half * 0.6F),
                                     ImVec2(center.x + half * 1.15F, center.y),
                                     ImVec2(center.x - half * 0.45F, center.y + half * 0.6F), color);
        return;
    }
    case HudGlyph::ellipse:
        draw_list->AddEllipseFilled(center, ImVec2(half * 1.1F, half * 0.68F), color);
        return;
    case HudGlyph::chevron: {
        const ImVec2 nose(center.x + half * 1.15F, center.y);
        const ImVec2 notch(center.x - half * 0.35F, center.y);
        draw_list->AddTriangleFilled(nose, ImVec2(center.x - half * 1.15F, center.y - half * 0.9F), notch, color);
        draw_list->AddTriangleFilled(nose, notch, ImVec2(center.x - half * 1.15F, center.y + half * 0.9F), color);
        return;
    }
    }
}

ImVec2 chip_size(const char* text) {
    return ImGui::CalcTextSize(text);
}

void draw_chip_at(ImVec2 origin, const char* text, const HudColor& tint, const HudPaint& paint, const HudChip& chip) {
    ImGui::GetWindowDrawList()->AddText(origin, packed(chip.filled ? tint : paint.text), text);
    ImGui::Dummy(chip_size(text));
}

}

void hud_spacer(float height) {
    ImGui::Dummy(ImVec2(0.0F, height));
}

void hud_push_font(HudFont font) {
    ImFont* chosen = font_for(font);
    ImGui::PushFont(chosen, legacy_size_of(chosen));
}

void hud_pop_font() {
    ImGui::PopFont();
}

void hud_headline(const HudPaint& paint, const char* text) {
    hud_push_font(HudFont::headline);
    ImGui::TextColored(to_imgui(paint.text), "%s", text);
    hud_pop_font();
}

void hud_caption(const HudPaint& paint, const char* text) {
    hud_push_font(HudFont::small);
    ImGui::TextColored(to_imgui(paint.muted), "%s", text);
    hud_pop_font();
}

void hud_small_row(const HudPaint& paint, const char* label, const char* value) {
    hud_push_font(HudFont::small);
    hud_value_row(paint, label, value);
    hud_pop_font();
}

void hud_right_text(const HudColor& color, const char* text) {
    const float width = ImGui::CalcTextSize(text).x;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - width));
    ImGui::TextColored(to_imgui(color), "%s", text);
}

void hud_legend_row(const HudPaint& paint, const HudColor& swatch, HudGlyph glyph, const char* label, const char* value) {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float line = ImGui::GetTextLineHeight();
    const float size = line * 0.8F;
    draw_glyph(ImGui::GetWindowDrawList(), glyph, ImVec2(origin.x + size * 0.6F, origin.y + line * 0.5F), size,
               packed(swatch));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + size * 1.2F + glyph_gap);
    hud_value_row(paint, label, value);
}

void hud_chip(const HudPaint& paint, const char* text, const HudColor& tint, const HudChip& chip) {
    if (chip.same_line) {
        ImGui::SameLine(0.0F, 14.0F);
    }
    draw_chip_at(ImGui::GetCursorScreenPos(), text, tint, paint, chip);
}

void hud_right_chip(const HudPaint& paint, const char* text, const HudColor& tint, const HudChip& chip) {
    const float width = chip_size(text).x;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - width));
    draw_chip_at(ImGui::GetCursorScreenPos(), text, tint, paint, chip);
}

void hud_hint_bar(const ScreenRect& viewport, const HudPaint& paint, std::span<const HookBinding> hints,
                  const HudHintBar& bar) {
    if (hints.empty()) {
        return;
    }
    hud_push_font(HudFont::small);
    float total = 0.0F;
    for (std::size_t index = 0; index < hints.size(); ++index) {
        const HookBinding& hint = hints[index];
        total += ImGui::CalcTextSize(hint.key.data(), hint.key.data() + hint.key.size()).x + hint_key_gap +
                 ImGui::CalcTextSize(hint.action.data(), hint.action.data() + hint.action.size()).x;
        total += index + 1 < hints.size() ? hint_gap : 0.0F;
    }
    const float line = ImGui::GetTextLineHeight();
    const float height = line + hint_padding_y * 2.0F;
    const float width = total + hint_padding_x * 2.0F;
    const float left = viewport.x + std::max(0.0F, (viewport.width - width) * 0.5F);
    const float top = viewport.y + bar.margin + bar.pivot_y * std::max(0.0F, viewport.height - height - 2.0F * bar.margin);
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    const HudColor scrim{paint.background.r, paint.background.g, paint.background.b, bar.scrim_alpha};
    draw_list->AddRectFilled(ImVec2(left, top), ImVec2(left + width, top + height), packed(scrim));
    float x = left + hint_padding_x;
    const float y = top + hint_padding_y;
    for (const HookBinding& hint : hints) {
        draw_list->AddText(ImVec2(x, y), packed(paint.text), hint.key.data(), hint.key.data() + hint.key.size());
        x += ImGui::CalcTextSize(hint.key.data(), hint.key.data() + hint.key.size()).x + hint_key_gap;
        draw_list->AddText(ImVec2(x, y), packed(paint.muted), hint.action.data(), hint.action.data() + hint.action.size());
        x += ImGui::CalcTextSize(hint.action.data(), hint.action.data() + hint.action.size()).x + hint_gap;
    }
    hud_pop_font();
}

}
