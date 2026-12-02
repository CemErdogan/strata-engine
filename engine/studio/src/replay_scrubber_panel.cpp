#include "replay_scrubber_panel.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "panel_widgets.h"
#include "theme.h"

namespace strata::studio {
namespace {

constexpr float timeline_height = 46.0F;
constexpr float timeline_margin = 6.0F;
constexpr float marker_half_width = 2.0F;
constexpr ImVec4 resimulate_color = ImVec4(0.55F, 0.62F, 0.72F, 0.30F);
constexpr ImVec4 ok_color = ImVec4(0.36F, 0.78F, 0.52F, 1.0F);

ImU32 to_u32(ImVec4 color) {
    return ImGui::ColorConvertFloat4ToU32(color);
}

std::string hash_text(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
    return text;
}

float tick_to_x(std::uint64_t tick, std::uint64_t begin, std::uint64_t end, float left, float right) {
    const double span = static_cast<double>(std::max<std::uint64_t>(end - begin, 1));
    const double fraction = static_cast<double>(tick - std::min(tick, begin)) / span;
    return left + static_cast<float>(fraction) * (right - left);
}

}

void ReplayScrubberPanel::draw_transport(EditorModel& model, const ReplayView& view) {
    if (ImGui::Button(model.playing ? "Pause" : "Play", ImVec2(64.0F, 0.0F))) {
        model.playing = !model.playing;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!view.can_step_back);
    if (ImGui::Button("Back", ImVec2(56.0F, 0.0F))) {
        step_back(model);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Step", ImVec2(56.0F, 0.0F))) {
        model.playing = false;
        if (view.can_step_forward) {
            jump_to_tick(model, view.tick + 1);
        } else {
            step_tick(model);
        }
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!view.ring_oldest || *view.ring_oldest == view.tick);
    if (ImGui::Button("To oldest", ImVec2(86.0F, 0.0F))) {
        scrub_to_tick(model, view.ring_oldest.value_or(view.tick));
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!view.can_step_forward);
    if (ImGui::Button("To latest", ImVec2(86.0F, 0.0F))) {
        scrub_to_tick(model, view.high_water);
    }
    ImGui::EndDisabled();

    bool keep = model.history.enabled;
    if (ImGui::Checkbox("Keep history", &keep)) {
        set_history_enabled(model, keep);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(84.0F);
    const std::string capacity_text = std::to_string(model.history.capacity) + " ticks";
    if (ImGui::BeginCombo("##history_capacity", capacity_text.c_str())) {
        for (const std::uint32_t option : history_capacity_options) {
            const std::string label = std::to_string(option) + " ticks";
            if (ImGui::Selectable(label.c_str(), option == model.history.capacity)) {
                set_history_capacity(model, option);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::TextColored(theme::muted_text(), "snapshot is taken inside every tick");
}

void ReplayScrubberPanel::draw_timeline(EditorModel& model, const ReplayView& view) {
    const float width = std::max(ImGui::GetContentRegionAvail().x, 80.0F);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##replay_timeline", ImVec2(width, timeline_height));
    const bool hovered = ImGui::IsItemHovered();
    const bool dragging = ImGui::IsItemActive();
    ImDrawList* list = ImGui::GetWindowDrawList();
    const float left = origin.x + timeline_margin;
    const float right = origin.x + width - timeline_margin;
    const float top = origin.y + 8.0F;
    const float bottom = origin.y + timeline_height - 8.0F;
    list->AddRectFilled(ImVec2(origin.x, origin.y), ImVec2(origin.x + width, origin.y + timeline_height),
                        to_u32(ImGui::GetStyleColorVec4(ImGuiCol_FrameBg)), 4.0F);
    if (!view.history_enabled || !view.ring_oldest) {
        return;
    }
    const std::uint64_t begin = view.timeline_begin;
    const std::uint64_t end = std::max(view.timeline_end, begin + 1);
    const std::uint64_t ring_newest = view.ring_newest.value_or(view.tick);
    list->AddRectFilled(ImVec2(left, top), ImVec2(right, bottom), to_u32(ImVec4(0.0F, 0.0F, 0.0F, 0.25F)), 2.0F);
    const float ring_right = tick_to_x(ring_newest, begin, end, left, right);
    list->AddRectFilled(ImVec2(left, top), ImVec2(ring_right, bottom), to_u32(theme::accent()), 2.0F);
    if (view.high_water > ring_newest) {
        list->AddRectFilled(ImVec2(ring_right, top), ImVec2(right, bottom), to_u32(resimulate_color), 2.0F);
    }
    const float marker = tick_to_x(view.tick, begin, end, left, right);
    list->AddRectFilled(ImVec2(marker - marker_half_width, origin.y + 2.0F),
                        ImVec2(marker + marker_half_width, origin.y + timeline_height - 2.0F),
                        to_u32(ImVec4(1.0F, 1.0F, 1.0F, 1.0F)), 1.0F);
    if (model.replay.recording) {
        list->AddRectFilled(ImVec2(left, bottom + 2.0F), ImVec2(ring_right, bottom + 5.0F),
                            to_u32(theme::severity_color(core::LogSeverity::error)));
    }
    if (hovered || dragging) {
        const float x = std::clamp(ImGui::GetIO().MousePos.x, left, right);
        const double fraction = static_cast<double>(x - left) / static_cast<double>(std::max(right - left, 1.0F));
        const std::uint64_t tick = begin + static_cast<std::uint64_t>(fraction * static_cast<double>(end - begin) + 0.5);
        ImGui::SetTooltip("tick %llu", static_cast<unsigned long long>(tick));
        if (dragging) {
            scrub_to_tick(model, tick);
        }
    }
    char label[48];
    std::snprintf(label, sizeof(label), "tick %llu", static_cast<unsigned long long>(begin));
    list->AddText(ImVec2(left, origin.y + timeline_height + 1.0F), to_u32(theme::muted_text()), label);
    std::snprintf(label, sizeof(label), "tick %llu", static_cast<unsigned long long>(end));
    list->AddText(ImVec2(right - ImGui::CalcTextSize(label).x, origin.y + timeline_height + 1.0F),
                  to_u32(theme::muted_text()), label);
    ImGui::Dummy(ImVec2(0.0F, ImGui::GetTextLineHeight() + 2.0F));
}

void ReplayScrubberPanel::draw_summary(const EditorModel& model, const ReplayView& view) {
    ImGui::Text("tick %llu", static_cast<unsigned long long>(view.tick));
    if (view.history_enabled && view.ring_oldest) {
        ImGui::SameLine(0.0F, 18.0F);
        ImGui::TextColored(theme::muted_text(), "ring ticks %llu to %llu  (%u of %u slots)",
                           static_cast<unsigned long long>(*view.ring_oldest),
                           static_cast<unsigned long long>(view.ring_newest.value_or(*view.ring_oldest)),
                           view.occupancy, view.capacity);
        if (view.high_water > view.ring_newest.value_or(view.tick)) {
            ImGui::SameLine(0.0F, 18.0F);
            ImGui::TextColored(theme::muted_text(), "resimulable to %llu",
                               static_cast<unsigned long long>(view.high_water));
        }
    }
    if (const auto hash = sim::scene_state_hash(model.state)) {
        ImGui::TextColored(theme::muted_text(), "state hash");
        ImGui::SameLine();
        ImGui::TextUnformatted(hash_text(*hash).c_str());
    }
    if (!view.history_enabled) {
        hint_text("History is off. Tick \"Keep history\" to store a snapshot of the world after every tick; "
                  "the timeline then shows the ticks that can be rewound to.");
    }
}

void ReplayScrubberPanel::draw_recording(EditorModel& model) {
    ImGui::SeparatorText("Recording");
    ReplayState& replay = model.replay;
    if (!replay.recording) {
        if (ImGui::Button("Record from tick 0")) {
            start_recording(model);
        }
    } else if (ImGui::Button("Stop recording")) {
        stop_recording(model);
    }
    ImGui::SameLine();
    if (replay.recording) {
        ImGui::TextColored(theme::severity_color(core::LogSeverity::error), "recording  %llu ticks",
                           static_cast<unsigned long long>(replay.recording_data.tick_count()));
    } else if (!replay.recording_data.scene.empty()) {
        ImGui::TextColored(theme::muted_text(), "last recording  %llu ticks of '%s'",
                           static_cast<unsigned long long>(replay.recording_data.tick_count()),
                           replay.recording_data.scene.c_str());
    } else {
        ImGui::TextColored(theme::muted_text(), "nothing recorded");
    }
    char path[256];
    std::snprintf(path, sizeof(path), "%s", replay.file_path.c_str());
    ImGui::SetNextItemWidth(-190.0F);
    if (ImGui::InputText("##recording_path", path, sizeof(path))) {
        replay.file_path = path;
    }
    ImGui::SameLine();
    if (ImGui::Button("Save")) {
        save_current_recording(model);
    }
    ImGui::SameLine();
    if (ImGui::Button("Load and replay")) {
        load_recording_file(model);
    }
    if (replay.playback) {
        ImGui::Text("replay  tick %llu of %llu", static_cast<unsigned long long>(model.state.tick),
                    static_cast<unsigned long long>(replay.playback_data.tick_count()));
        ImGui::SameLine();
        if (replay.playback_divergence) {
            ImGui::TextColored(theme::severity_color(core::LogSeverity::error), "diverged at tick %llu",
                               static_cast<unsigned long long>(replay.playback_divergence->tick));
        } else {
            ImGui::TextColored(ok_color, "hashes match");
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Stop replay")) {
            stop_playback(model);
        }
    }
    if (!replay.status.empty()) {
        ImGui::TextColored(theme::muted_text(), "%s", replay.status.c_str());
    }
}

void ReplayScrubberPanel::draw(bool* open, EditorModel& model) {
    if (ImGui::Begin("Replay Scrubber", open)) {
        const ReplayView view = build_replay_view(model.state, model.replay, model.history);
        draw_transport(model, view);
        ImGui::Spacing();
        draw_timeline(model, view);
        draw_summary(model, view);
        if (view.history_enabled && view.ring_oldest) {
            if (!editing_jump_) {
                jump_target_ = view.tick;
            }
            ImGui::SetNextItemWidth(120.0F);
            ImGui::InputScalar("##jump_tick", ImGuiDataType_U64, &jump_target_, nullptr, nullptr, "%llu");
            editing_jump_ = ImGui::IsItemActive();
            ImGui::SameLine();
            if (ImGui::Button("Jump to tick")) {
                if (!scrub_to_tick(model, jump_target_)) {
                    model.replay.status = "that tick is outside the ring and the resimulable range";
                }
            }
        }
        draw_recording(model);
    }
    ImGui::End();
}

}
