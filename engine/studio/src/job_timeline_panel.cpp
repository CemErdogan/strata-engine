#include "job_timeline_panel.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "strata/core/math_functions.h"
#include "theme.h"

namespace strata::studio {
namespace {

constexpr float lane_label_width = 118.0F;
constexpr float ruler_height = 24.0F;
constexpr float bar_height = 18.0F;
constexpr float bar_gap = 2.0F;
constexpr float lane_padding = 5.0F;
constexpr float stage_row_height = 26.0F;
constexpr double minimum_span_ns = 200.0;
constexpr double zoom_step = 1.18;

std::string format_time(double nanoseconds) {
    char text[48];
    if (nanoseconds >= 1.0e6) {
        std::snprintf(text, sizeof(text), "%.3f ms", nanoseconds / 1.0e6);
    } else if (nanoseconds >= 1.0e3) {
        std::snprintf(text, sizeof(text), "%.1f \xC2\xB5s", nanoseconds / 1.0e3);
    } else {
        std::snprintf(text, sizeof(text), "%.0f ns", nanoseconds);
    }
    return text;
}

std::string format_tick_label(std::uint64_t nanoseconds, double span_ns) {
    char text[48];
    if (span_ns >= 2.0e6) {
        std::snprintf(text, sizeof(text), "%.1f", static_cast<double>(nanoseconds) / 1.0e6);
    } else if (span_ns >= 2.0e3) {
        std::snprintf(text, sizeof(text), "%.0f", static_cast<double>(nanoseconds) / 1.0e3);
    } else {
        std::snprintf(text, sizeof(text), "%llu", static_cast<unsigned long long>(nanoseconds));
    }
    return text;
}

const char* ruler_unit(double span_ns) {
    if (span_ns >= 2.0e6) {
        return "ms";
    }
    if (span_ns >= 2.0e3) {
        return "\xC2\xB5s";
    }
    return "ns";
}

ImU32 color_u32(ImVec4 color, float alpha) {
    color.w = alpha;
    return ImGui::ColorConvertFloat4ToU32(color);
}

void draw_bar_label(ImDrawList* list, const ImVec2& min, const ImVec2& max, const std::string& long_text,
                    const std::string& short_text) {
    const float room = max.x - min.x - 8.0F;
    const std::string* chosen = nullptr;
    if (ImGui::CalcTextSize(long_text.c_str()).x <= room) {
        chosen = &long_text;
    } else if (ImGui::CalcTextSize(short_text.c_str()).x <= room) {
        chosen = &short_text;
    }
    if (chosen != nullptr) {
        list->AddText(ImVec2(min.x + 4.0F, min.y + 0.5F * (max.y - min.y - ImGui::GetTextLineHeight())),
                      ImGui::ColorConvertFloat4ToU32(ImVec4(0.05F, 0.06F, 0.08F, 1.0F)), chosen->c_str());
    }
}

}

void JobTimelinePanel::fit_view(const TimelineFrame& frame) {
    const double total = static_cast<double>(std::max<std::uint64_t>(frame.total_ns, 1));
    view_begin_ns_ = -0.02 * total;
    view_span_ns_ = 1.04 * total;
}

void JobTimelinePanel::draw_controls(const EditorModel& model, std::size_t frame_count) {
    if (model.synthetic_timing) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::severity_color(core::LogSeverity::warn));
        ImGui::TextWrapped("synthetic timings (capture mode): job times are derived from the seed, the schedule is real");
        ImGui::PopStyleColor();
    } else {
        ImGui::Checkbox("Record in background", &recording_);
        ImGui::SameLine();
        ImGui::TextColored(theme::muted_text(), "Capture is on only while this panel is visible or recording.");
    }
    if (frame_count > 0) {
        ImGui::Checkbox("Follow newest tick", &follow_latest_);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(220.0F);
        const int last = static_cast<int>(frame_count) - 1;
        if (follow_latest_) {
            picked_ = last;
        }
        picked_ = std::clamp(picked_, 0, last);
        if (ImGui::SliderInt("##tick_picker", &picked_, 0, last, "tick history slot %d")) {
            follow_latest_ = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Fit")) {
            fit_requested_ = true;
        }
    }
}

void JobTimelinePanel::draw_canvas(const EditorModel& model, const TimelineFrame& frame) {
    const ecs::Scheduler& scheduler = model.state.simulation->scheduler();
    const ImVec2 available = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("##timeline_canvas", ImVec2(0.0F, std::max(available.y, 120.0F)), ImGuiChildFlags_Borders,
                      ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* list = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float full_width = ImGui::GetContentRegionAvail().x;
    const float plot_left = origin.x + lane_label_width;
    const float plot_width = std::max(40.0F, full_width - lane_label_width - 6.0F);

    float content_height = ruler_height + stage_row_height;
    std::vector<float> lane_top(frame.lanes.size());
    for (std::size_t lane = 0; lane < frame.lanes.size(); ++lane) {
        lane_top[lane] = content_height;
        content_height += 2.0F * lane_padding + static_cast<float>(frame.lanes[lane].depth_count) * (bar_height + bar_gap);
    }
    ImGui::InvisibleButton("##timeline_input", ImVec2(full_width, content_height),
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered_canvas = ImGui::IsItemHovered();
    ImGuiIO& io = ImGui::GetIO();
    if (fit_requested_) {
        fit_view(frame);
        fit_requested_ = false;
    }
    const double ns_per_pixel = view_span_ns_ / static_cast<double>(plot_width);
    if (hovered_canvas && io.MouseWheel != 0.0F) {
        const double anchor_fraction = std::clamp(static_cast<double>(io.MousePos.x - plot_left) / plot_width, 0.0, 1.0);
        const double anchor_ns = view_begin_ns_ + anchor_fraction * view_span_ns_;
        const double factor = static_cast<double>(core::math::pow(static_cast<float>(zoom_step), -io.MouseWheel));
        view_span_ns_ = std::clamp(view_span_ns_ * factor, minimum_span_ns, 4.0 * static_cast<double>(std::max<std::uint64_t>(frame.total_ns, 1000)));
        view_begin_ns_ = anchor_ns - anchor_fraction * view_span_ns_;
    }
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0F)) {
        view_begin_ns_ -= static_cast<double>(io.MouseDelta.x) * ns_per_pixel;
    }
    if (hovered_canvas && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        fit_requested_ = true;
    }

    const double begin_ns = view_begin_ns_;
    const double span_ns = view_span_ns_;
    const auto to_x = [&](double nanoseconds) {
        return plot_left + static_cast<float>((nanoseconds - begin_ns) / span_ns) * plot_width;
    };
    const ImVec4 muted = theme::muted_text();
    const float plot_right = plot_left + plot_width;
    const float bottom = origin.y + content_height;

    list->PushClipRect(ImVec2(origin.x, origin.y), ImVec2(origin.x + full_width, bottom), true);
    const std::uint64_t step = nice_tick_step_ns(span_ns, std::max(2, static_cast<int>(plot_width / 90.0F)));
    const std::int64_t first_tick = static_cast<std::int64_t>(std::floor(begin_ns / static_cast<double>(step)));
    const std::int64_t last_tick = static_cast<std::int64_t>(std::ceil((begin_ns + span_ns) / static_cast<double>(step)));
    list->PushClipRect(ImVec2(plot_left, origin.y), ImVec2(plot_right, bottom), true);
    for (std::int64_t index = first_tick; index <= last_tick; ++index) {
        if (index < 0) {
            continue;
        }
        const std::uint64_t value = static_cast<std::uint64_t>(index) * step;
        const float x = to_x(static_cast<double>(value));
        list->AddLine(ImVec2(x, origin.y + ruler_height - 6.0F), ImVec2(x, bottom), color_u32(muted, 0.16F));
        const std::string label = format_tick_label(value, span_ns);
        list->AddText(ImVec2(x + 3.0F, origin.y + 2.0F), ImGui::ColorConvertFloat4ToU32(muted), label.c_str());
    }
    list->PopClipRect();
    char unit_text[48];
    std::snprintf(unit_text, sizeof(unit_text), "time (%s)", ruler_unit(span_ns));
    list->AddText(ImVec2(origin.x + 4.0F, origin.y + 2.0F), ImGui::ColorConvertFloat4ToU32(muted), unit_text);
    list->AddLine(ImVec2(origin.x, origin.y + ruler_height), ImVec2(origin.x + full_width, origin.y + ruler_height),
                  color_u32(muted, 0.5F));

    list->PushClipRect(ImVec2(plot_left, origin.y + ruler_height), ImVec2(plot_right, bottom), true);
    const float stage_top = origin.y + ruler_height + 3.0F;
    const float stage_bottom = stage_top + stage_row_height - 8.0F;
    enum class HitKind { stage, apply, job };
    struct Hit {
        ImVec2 min;
        ImVec2 max;
        HitKind kind;
        std::size_t lane;
        std::size_t index;
    };
    std::vector<Hit> hits;
    for (const TimelineStageBar& stage : frame.stages) {
        const ImVec2 min(to_x(static_cast<double>(stage.begin_ns)), stage_top);
        const ImVec2 max(std::max(min.x + 1.0F, to_x(static_cast<double>(stage.end_ns))), stage_bottom);
        list->AddRectFilled(min, max, color_u32(theme::series_color(stage.stage), 0.30F), 3.0F);
        list->AddRect(min, max, color_u32(theme::series_color(stage.stage), 0.9F), 3.0F);
        char short_label[24];
        std::snprintf(short_label, sizeof(short_label), "S%u", stage.stage);
        char long_label[48];
        std::snprintf(long_label, sizeof(long_label), "stage %u", stage.stage);
        const float room = max.x - min.x - 8.0F;
        const char* shown = ImGui::CalcTextSize(long_label).x <= room ? long_label
                            : ImGui::CalcTextSize(short_label).x <= room ? short_label
                                                                          : nullptr;
        if (shown != nullptr) {
            list->AddText(ImVec2(min.x + 4.0F, min.y + 0.5F * (max.y - min.y - ImGui::GetTextLineHeight())),
                          ImGui::GetColorU32(ImGuiCol_Text), shown);
        }
        hits.push_back(Hit{min, max, HitKind::stage, 0, static_cast<std::size_t>(&stage - frame.stages.data())});
    }
    if (frame.apply_end_ns > frame.apply_begin_ns) {
        const ImVec2 min(to_x(static_cast<double>(frame.apply_begin_ns)), stage_top);
        const ImVec2 max(std::max(min.x + 1.0F, to_x(static_cast<double>(frame.apply_end_ns))), stage_bottom);
        list->AddRectFilled(min, max, color_u32(muted, 0.35F), 3.0F);
        list->AddRect(min, max, color_u32(muted, 0.9F), 3.0F);
        if (ImGui::CalcTextSize("apply").x <= max.x - min.x - 8.0F) {
            list->AddText(ImVec2(min.x + 4.0F, min.y + 0.5F * (max.y - min.y - ImGui::GetTextLineHeight())),
                          ImGui::GetColorU32(ImGuiCol_Text), "apply");
        }
        hits.push_back(Hit{min, max, HitKind::apply, 0, 0});
    }

    for (std::size_t lane = 0; lane < frame.lanes.size(); ++lane) {
        const float top = origin.y + lane_top[lane];
        const float lane_height = 2.0F * lane_padding + static_cast<float>(frame.lanes[lane].depth_count) * (bar_height + bar_gap);
        if (lane % 2 == 1) {
            list->AddRectFilled(ImVec2(plot_left, top), ImVec2(plot_right, top + lane_height), color_u32(muted, 0.05F));
        }
        for (const TimelineBar& bar : frame.lanes[lane].bars) {
            const float y = top + lane_padding + static_cast<float>(bar.depth) * (bar_height + bar_gap);
            const ImVec2 min(to_x(static_cast<double>(bar.begin_ns)), y);
            const ImVec2 max(std::max(min.x + 1.0F, to_x(static_cast<double>(bar.end_ns))), y + bar_height);
            if (max.x < plot_left || min.x > plot_right) {
                continue;
            }
            const ImVec4 base = bar.known_system ? theme::series_color(bar.stage) : muted;
            list->AddRectFilled(min, max, color_u32(base, bar.depth == 0 ? 0.95F : 0.78F), 2.0F);
            list->AddRect(min, max, ImGui::ColorConvertFloat4ToU32(ImVec4(0.05F, 0.06F, 0.08F, 1.0F)), 2.0F);
            std::string long_text = "?";
            std::string short_text = "?";
            if (bar.known_system) {
                short_text = scheduler.system(bar.system).name;
                long_text = "S" + std::to_string(bar.stage) + " " + short_text;
            }
            draw_bar_label(list, min, max, long_text, short_text);
            hits.push_back(Hit{min, max, HitKind::job, lane, static_cast<std::size_t>(&bar - frame.lanes[lane].bars.data())});
        }
    }
    list->PopClipRect();

    for (std::size_t lane = 0; lane < frame.lanes.size(); ++lane) {
        const float top = origin.y + lane_top[lane];
        list->AddLine(ImVec2(origin.x, top), ImVec2(origin.x + full_width, top), color_u32(muted, 0.25F));
        char label[40];
        std::snprintf(label, sizeof(label), lane == 0 ? "context %zu (caller)" : "context %zu", lane);
        list->AddText(ImVec2(origin.x + 6.0F, top + lane_padding), ImGui::ColorConvertFloat4ToU32(muted), label);
    }
    list->AddText(ImVec2(origin.x + 6.0F, stage_top + 1.0F), ImGui::ColorConvertFloat4ToU32(muted), "stages");
    list->AddLine(ImVec2(plot_left, origin.y), ImVec2(plot_left, bottom), color_u32(muted, 0.5F));
    list->PopClipRect();

    if (hovered_canvas) {
        const ImVec2 mouse = io.MousePos;
        for (auto it = hits.rbegin(); it != hits.rend(); ++it) {
            if (mouse.x < plot_left || mouse.x < it->min.x || mouse.x > it->max.x || mouse.y < it->min.y ||
                mouse.y > it->max.y) {
                continue;
            }
            ImGui::BeginTooltip();
            if (it->kind == HitKind::stage) {
                const TimelineStageBar& stage = frame.stages[it->index];
                ImGui::Text("stage %u", stage.stage);
                ImGui::TextColored(muted, "%s", format_time(static_cast<double>(stage.end_ns - stage.begin_ns)).c_str());
            } else if (it->kind == HitKind::apply) {
                ImGui::TextUnformatted("apply commands");
                ImGui::TextColored(muted, "%s", format_time(static_cast<double>(frame.apply_end_ns - frame.apply_begin_ns)).c_str());
                ImGui::TextColored(muted, "command buffers merged in canonical order");
            } else {
                const TimelineBar& bar = frame.lanes[it->lane].bars[it->index];
                ImGui::TextUnformatted(bar.known_system ? scheduler.system(bar.system).name.c_str() : "unlabelled job");
                if (bar.known_system) {
                    ImGui::TextColored(muted, "stage %u, system %u", bar.stage, bar.system);
                }
                ImGui::TextColored(muted, "context %zu, nesting level %u", it->lane, bar.depth);
                ImGui::TextColored(muted, "%s from %s after tick start",
                                   format_time(static_cast<double>(bar.end_ns - bar.begin_ns)).c_str(),
                                   format_time(static_cast<double>(bar.begin_ns)).c_str());
            }
            ImGui::EndTooltip();
            break;
        }
    }
    ImGui::EndChild();
}

void JobTimelinePanel::draw(bool* open, EditorModel& model) {
    const bool visible = ImGui::Begin("Job Timeline", open);
    shown_ = visible && !model.synthetic_timing;
    if (visible) {
        const std::vector<ecs::TickTiming>& history = model.timing_history;
        draw_controls(model, history.size());
        if (!model.state.simulation) {
            ImGui::TextColored(theme::muted_text(), "The scene has not run a tick yet.");
        } else if (history.empty()) {
            ImGui::TextColored(theme::muted_text(),
                               "No tick has been recorded yet. Capture starts with the next tick while this panel is "
                               "visible; run or step the simulation.");
        } else {
            const std::size_t index = static_cast<std::size_t>(std::clamp(picked_, 0, static_cast<int>(history.size()) - 1));
            const TimelineFrame frame = build_timeline_frame(history[index], model.state.simulation->scheduler().layout());
            ImGui::TextColored(theme::muted_text(),
                               "tick %llu   %u execution contexts   %llu jobs   tick span %s   dropped events %llu",
                               static_cast<unsigned long long>(frame.tick), frame.thread_count,
                               static_cast<unsigned long long>(frame.event_count),
                               format_time(static_cast<double>(frame.total_ns)).c_str(),
                               static_cast<unsigned long long>(frame.dropped_events));
            ImGui::PushStyleColor(ImGuiCol_Text, theme::muted_text());
            ImGui::TextWrapped("Wheel zooms about the cursor, drag pans, double-click or Fit shows the whole tick. "
                               "Bars nest when a system task waits on its own parallel loop.");
            ImGui::PopStyleColor();
            draw_canvas(model, frame);
        }
    }
    ImGui::End();
}

}
