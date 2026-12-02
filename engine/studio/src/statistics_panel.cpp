#include "statistics_panel.h"

#include <imgui.h>
#include <implot.h>

#include <algorithm>
#include <limits>

#include "panel_widgets.h"
#include "theme.h"

namespace strata::studio {
namespace {

void readout_row(const char* name, const core::SampleWindow& window, const char* format) {
    const core::SampleSummary summary = window.summary();
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::TextUnformatted(name);
    const double values[] = {window.latest(), summary.mean, summary.p50, summary.p95, summary.p99, summary.max};
    int column = 1;
    for (const double value : values) {
        ImGui::TableSetColumnIndex(column++);
        if (summary.count == 0) {
            ImGui::TextDisabled("-");
        } else {
            ImGui::Text(format, value);
        }
    }
}

}

void StatisticsPanel::draw_readouts(const EditorModel& model) {
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                      ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings;
    if (ImGui::BeginTable("##readouts", 7, flags)) {
        ImGui::TableSetupColumn("ms", ImGuiTableColumnFlags_WidthStretch, 1.6F);
        for (const char* name : {"last", "mean", "p50", "p95", "p99", "max"}) {
            ImGui::TableSetupColumn(name, ImGuiTableColumnFlags_WidthStretch, 1.0F);
        }
        ImGui::TableHeadersRow();
        readout_row("frame", model.frame_ms, "%.2f");
        readout_row("tick", model.tick_ms, "%.4f");
        ImGui::EndTable();
    }
}

void StatisticsPanel::draw_series(const char* id, const char* title, const core::SampleWindow& window,
                                  float height) {
    ImGui::TextColored(theme::muted_text(), "%s", title);
    constexpr ImPlotFlags plot_flags = ImPlotFlags_NoLegend | ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect |
                                       ImPlotFlags_NoMouseText | ImPlotFlags_NoInputs;
    if (ImPlot::BeginPlot(id, ImVec2(-1.0F, height), plot_flags)) {
        ImPlot::SetupAxes(nullptr, nullptr, ImPlotAxisFlags_NoTickLabels | ImPlotAxisFlags_NoLabel,
                          ImPlotAxisFlags_AutoFit);
        ImPlot::SetupAxisLimits(ImAxis_X1, 0.0, static_cast<double>(std::max<std::size_t>(window.size(), 2) - 1), ImPlotCond_Always);
        ImPlot::SetupAxisLimitsConstraints(ImAxis_Y1, 0.0, std::numeric_limits<double>::max());
        window.copy_oldest_first(scratch_);
        if (!scratch_.empty()) {
            const core::SampleSummary summary = window.summary();
            ImPlotSpec line_spec;
            line_spec.LineColor = theme::plot_line_color();
            line_spec.LineWeight = 1.6F;
            ImPlot::PlotLine("samples", scratch_.data(), static_cast<int>(scratch_.size()), 1.0, 0.0, line_spec);
            const double markers[] = {summary.p50, summary.p99};
            ImPlotSpec marker_spec;
            marker_spec.LineColor = theme::muted_text();
            marker_spec.LineWeight = 1.0F;
            marker_spec.Flags = ImPlotInfLinesFlags_Horizontal;
            ImPlot::PlotInfLines("p50 p99", markers, 2, marker_spec);
        }
        ImPlot::EndPlot();
    }
}

void StatisticsPanel::draw(bool* open, const EditorModel& model) {
    if (ImGui::Begin("Statistics", open)) {
        if (model.synthetic_timing) {
            ImGui::TextColored(theme::severity_color(core::LogSeverity::warn),
                               "synthetic samples (capture mode)");
        }
        draw_readouts(model);
        if (model.frame_ms.size() == 0 && model.tick_ms.size() == 0) {
            hint_text("No samples yet. Press Play or Step and the frame and tick times appear here.");
        }
        ImGui::Spacing();
        const float spacing = ImGui::GetStyle().ItemSpacing.y;
        const float label_height = ImGui::GetTextLineHeight() + spacing;
        const float remaining = ImGui::GetContentRegionAvail().y;
        constexpr float stacked_minimum_height = 300.0F;
        if (remaining >= stacked_minimum_height) {
            const float plot_height = std::max(60.0F, (remaining - 2.0F * label_height - spacing) * 0.5F);
            draw_series("##frame_plot", "frame time (ms), newest on the right", model.frame_ms, plot_height);
            draw_series("##tick_plot", "tick time (ms), newest on the right", model.tick_ms, plot_height);
        } else if (ImGui::BeginTable("##series", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings)) {
            const float plot_height = std::max(44.0F, remaining - label_height - 3.0F * spacing);
            ImGui::TableNextColumn();
            draw_series("##frame_plot", "frame time (ms), newest on the right", model.frame_ms, plot_height);
            ImGui::TableNextColumn();
            draw_series("##tick_plot", "tick time (ms), newest on the right", model.tick_ms, plot_height);
            ImGui::EndTable();
        }
    }
    ImGui::End();
}

}
