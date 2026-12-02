#include "benchmark_runner_panel.h"

#include <imgui.h>
#include <implot.h>

#include <algorithm>
#include <cstdio>
#include <format>
#include <map>
#include <utility>

#include "theme.h"

namespace strata::studio {
namespace {

constexpr std::array<sim::WorkloadId, 4> workload_choices = {sim::WorkloadId::w1_flocking,
                                                             sim::WorkloadId::w2_particles,
                                                             sim::WorkloadId::w3_pile,
                                                             sim::WorkloadId::w4_churn};
constexpr std::array<sim::Architecture, 3> architecture_choices = {sim::Architecture::oop, sim::Architecture::entt,
                                                                   sim::Architecture::strata};
constexpr std::array<const char*, 3> architecture_labels = {"OOP", "EnTT", "Strata"};
constexpr std::array<std::uint32_t, 5> entity_choices = {1000, 10000, 50000, 100000, 250000};
constexpr std::size_t default_enabled_entity_count = 3;
constexpr float label_column_width = 96.0F;
constexpr float plot_height_fraction = 0.5F;
constexpr std::size_t export_buffer_size = 256;
constexpr double axis_padding_factor = 2.5;

std::size_t architecture_index(sim::Architecture architecture) {
    return static_cast<std::size_t>(architecture == sim::Architecture::oop ? 0 : architecture == sim::Architecture::entt ? 1 : 2);
}

std::string format_count(std::uint32_t value) {
    if (value >= 1000 && value % 1000 == 0) {
        return std::format("{}k", value / 1000);
    }
    return std::to_string(value);
}

void label_cell(const char* text) {
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::muted_text(), "%s", text);
    ImGui::TableSetColumnIndex(1);
}

}

std::span<const sim::WorkloadId> benchmark_workload_choices() noexcept {
    return workload_choices;
}

BenchmarkRunnerPanel::BenchmarkRunnerPanel(sim::WorkloadFactory factory,
                                           const std::vector<std::uint32_t>& thread_choices)
    : session_(factory), thread_options_(thread_choices) {
    entity_options_.assign(entity_choices.begin(), entity_choices.end());
    entity_enabled_.assign(entity_options_.size(), false);
    for (std::size_t index = 0; index < default_enabled_entity_count; ++index) {
        entity_enabled_[index] = true;
    }
    thread_enabled_.assign(thread_options_.size(), false);
    for (std::size_t index = 0; index < thread_options_.size(); ++index) {
        thread_enabled_[index] = thread_options_[index] == 1;
    }
}

void BenchmarkRunnerPanel::load_capture_results(std::vector<sim::BenchResult> results) {
    session_.load_results(std::move(results));
}

BenchmarkRequest BenchmarkRunnerPanel::build_request() const {
    BenchmarkRequest request;
    request.workload = workload_choices[workload_index_];
    for (std::size_t index = 0; index < architecture_choices.size(); ++index) {
        if (architecture_enabled_[index]) {
            request.architectures.push_back(architecture_choices[index]);
        }
    }
    for (std::size_t index = 0; index < entity_options_.size(); ++index) {
        if (entity_enabled_[index]) {
            request.entities.push_back(entity_options_[index]);
        }
    }
    for (std::size_t index = 0; index < thread_options_.size(); ++index) {
        if (thread_enabled_[index]) {
            request.threads.push_back(thread_options_[index]);
        }
    }
    request.warmup_ticks = warmup_ticks_;
    request.measured_ticks = measured_ticks_;
    request.runs = runs_;
    request.seed = seed_;
    return request;
}

void BenchmarkRunnerPanel::start_sweep(EditorModel& model) {
    if (auto started = session_.start(build_request()); !started) {
        status_ = started.error();
        status_is_error_ = true;
        return;
    }
    status_.clear();
    status_is_error_ = false;
    model.log->write(core::LogSeverity::info,
                     std::format("benchmark sweep started: {} configurations in a background world",
                                 session_.progress().total));
}

void BenchmarkRunnerPanel::export_results(EditorModel& model) {
    auto written = session_.export_csv(export_directory_);
    if (!written) {
        status_ = written.error();
        status_is_error_ = true;
        return;
    }
    status_ = std::format("wrote {} CSV files to {}", written->size(), export_directory_);
    status_is_error_ = false;
    model.log->write(core::LogSeverity::info, status_);
}

void BenchmarkRunnerPanel::report_transitions(EditorModel& model) {
    const BenchmarkProgress progress = session_.progress();
    if (was_running_ && !progress.running) {
        if (progress.error.empty()) {
            model.log->write(core::LogSeverity::info,
                             std::format("benchmark sweep finished: {} configurations", progress.completed));
        } else if (progress.error == "cancelled") {
            model.log->write(core::LogSeverity::warn,
                             std::format("benchmark sweep cancelled after {} of {} configurations", progress.completed,
                                         progress.total));
        } else {
            model.log->write(core::LogSeverity::error, "benchmark sweep failed: " + progress.error);
            status_ = progress.error;
            status_is_error_ = true;
        }
    }
    was_running_ = progress.running;
}

void BenchmarkRunnerPanel::refresh_rows() {
    const std::uint64_t generation = session_.generation();
    if (generation == seen_generation_) {
        return;
    }
    seen_generation_ = generation;
    rows_.clear();
    for (const BenchmarkResultPtr& result : session_.results()) {
        BenchmarkRow row;
        row.settings = result->settings;
        row.summary = sim::summarize_bench(*result);
        row.bytes_per_entity = result->storage.bytes_per_entity();
        rows_.push_back(row);
    }
}

void BenchmarkRunnerPanel::draw_form() {
    const bool running = session_.progress().running;
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings;
    ImGui::BeginDisabled(running);
    if (ImGui::BeginTable("##benchmark_form", 2, flags)) {
        ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, label_column_width);
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
        label_cell("Workload");
        ImGui::SetNextItemWidth(150.0F);
        const std::string workload_text(sim::workload_name(workload_choices[workload_index_]));
        if (ImGui::BeginCombo("##workload", workload_text.c_str())) {
            for (std::size_t index = 0; index < workload_choices.size(); ++index) {
                const std::string name(sim::workload_name(workload_choices[index]));
                if (ImGui::Selectable(name.c_str(), index == workload_index_)) {
                    workload_index_ = index;
                }
            }
            ImGui::EndCombo();
        }
        label_cell("Architecture");
        for (std::size_t index = 0; index < architecture_choices.size(); ++index) {
            if (index > 0) {
                ImGui::SameLine();
            }
            ImGui::Checkbox(architecture_labels[index], &architecture_enabled_[index]);
        }
        label_cell("Entities");
        for (std::size_t index = 0; index < entity_options_.size(); ++index) {
            if (index > 0) {
                ImGui::SameLine();
            }
            bool enabled = entity_enabled_[index];
            const std::string label = format_count(entity_options_[index]) + "##entities" + std::to_string(index);
            if (ImGui::Checkbox(label.c_str(), &enabled)) {
                entity_enabled_[index] = enabled;
            }
        }
        label_cell("Threads");
        for (std::size_t index = 0; index < thread_options_.size(); ++index) {
            if (index > 0) {
                ImGui::SameLine();
            }
            bool enabled = thread_enabled_[index];
            const std::string label = std::to_string(thread_options_[index]) + "##threads" + std::to_string(index);
            if (ImGui::Checkbox(label.c_str(), &enabled)) {
                thread_enabled_[index] = enabled;
            }
        }
        ImGui::SameLine();
        ImGui::TextColored(theme::muted_text(), "(Strata only)");
        label_cell("Ticks");
        ImGui::SetNextItemWidth(78.0F);
        ImGui::InputScalar("warm-up##warmup", ImGuiDataType_U32, &warmup_ticks_);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(78.0F);
        ImGui::InputScalar("measured##ticks", ImGuiDataType_U32, &measured_ticks_);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(60.0F);
        ImGui::InputScalar("runs##runs", ImGuiDataType_U32, &runs_);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(78.0F);
        ImGui::InputScalar("seed##seed", ImGuiDataType_U64, &seed_);
        ImGui::EndTable();
    }
    ImGui::EndDisabled();
}

void BenchmarkRunnerPanel::draw_run_controls(EditorModel& model) {
    const BenchmarkProgress progress = session_.progress();
    ImGui::BeginDisabled(progress.running || !session_.can_run() || model.synthetic_timing);
    if (ImGui::Button("Run sweep", ImVec2(96.0F, 0.0F))) {
        start_sweep(model);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!progress.running);
    if (ImGui::Button("Cancel", ImVec2(72.0F, 0.0F))) {
        session_.cancel();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    const float fraction = progress.total == 0 ? 0.0F : static_cast<float>(progress.completed) / static_cast<float>(progress.total);
    const std::string overlay = std::format("{} / {}", progress.completed, progress.total);
    ImGui::ProgressBar(fraction, ImVec2(150.0F, 0.0F), overlay.c_str());
    ImGui::SameLine();
    ImGui::BeginDisabled(rows_.empty());
    if (ImGui::Button("Export CSV", ImVec2(96.0F, 0.0F))) {
        export_results(model);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    char buffer[export_buffer_size];
    std::snprintf(buffer, sizeof(buffer), "%s", export_directory_.c_str());
    ImGui::SetNextItemWidth(-1.0F);
    if (ImGui::InputText("##export_directory", buffer, sizeof(buffer))) {
        export_directory_ = buffer;
    }
    if (!session_.can_run()) {
        ImGui::TextColored(theme::severity_color(core::LogSeverity::warn), "no workload factory was supplied");
    }
    if (!status_.empty()) {
        ImGui::TextColored(theme::severity_color(status_is_error_ ? core::LogSeverity::error : core::LogSeverity::info),
                           "%s", status_.c_str());
    }
}

void BenchmarkRunnerPanel::draw_plot() {
    const float height = std::max(190.0F, ImGui::GetContentRegionAvail().y * plot_height_fraction);
    constexpr ImPlotFlags flags = ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect | ImPlotFlags_NoInputs;
    if (!ImPlot::BeginPlot("##benchmark_plot", ImVec2(-1.0F, height), flags)) {
        return;
    }
    ImPlot::SetupAxes("entities", "median tick time (ms)");
    double x_low = 1.0e3;
    double x_high = 1.0e5;
    double y_low = 1.0e-3;
    double y_high = 1.0;
    if (!rows_.empty()) {
        x_low = x_high = static_cast<double>(rows_.front().settings.entities);
        y_low = y_high = std::max(rows_.front().summary.median_ms, 1.0e-6);
        for (const BenchmarkRow& row : rows_) {
            x_low = std::min(x_low, static_cast<double>(row.settings.entities));
            x_high = std::max(x_high, static_cast<double>(row.settings.entities));
            y_low = std::min(y_low, std::max(row.summary.median_ms, 1.0e-6));
            y_high = std::max(y_high, std::max(row.summary.median_ms, 1.0e-6));
        }
    }
    ImPlot::SetupAxisLimits(ImAxis_X1, x_low / axis_padding_factor, x_high * axis_padding_factor, ImPlotCond_Always);
    ImPlot::SetupAxisLimits(ImAxis_Y1, y_low / axis_padding_factor, y_high * axis_padding_factor, ImPlotCond_Always);
    ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Log10);
    ImPlot::SetupAxisScale(ImAxis_Y1, ImPlotScale_Log10);
    ImPlot::SetupLegend(ImPlotLocation_NorthWest);
    std::map<std::pair<std::size_t, std::uint32_t>, std::vector<const BenchmarkRow*>> series;
    std::map<std::size_t, std::size_t> threads_per_architecture;
    for (const BenchmarkRow& row : rows_) {
        series[{architecture_index(row.settings.architecture), row.settings.threads}].push_back(&row);
    }
    for (const auto& entry : series) {
        ++threads_per_architecture[entry.first.first];
    }
    std::map<std::size_t, std::size_t> emitted_per_architecture;
    constexpr std::array<ImPlotMarker, 4> markers = {ImPlotMarker_Circle, ImPlotMarker_Square, ImPlotMarker_Diamond,
                                                     ImPlotMarker_Up};
    for (auto& entry : series) {
        std::vector<const BenchmarkRow*>& points = entry.second;
        std::sort(points.begin(), points.end(), [](const BenchmarkRow* left, const BenchmarkRow* right) {
            return left->settings.entities < right->settings.entities;
        });
        std::vector<double> xs;
        std::vector<double> ys;
        for (const BenchmarkRow* point : points) {
            xs.push_back(static_cast<double>(point->settings.entities));
            ys.push_back(std::max(point->summary.median_ms, 1.0e-6));
        }
        const std::size_t architecture = entry.first.first;
        std::string label = architecture_labels[architecture];
        if (threads_per_architecture[architecture] > 1) {
            label += std::format(" t={}", entry.first.second);
        }
        ImPlotSpec spec;
        spec.LineColor = theme::series_color(architecture);
        spec.LineWeight = 1.8F;
        spec.Marker = markers[emitted_per_architecture[architecture]++ % markers.size()];
        spec.MarkerSize = 4.0F;
        spec.MarkerFillColor = theme::series_color(architecture);
        spec.MarkerLineColor = theme::series_color(architecture);
        ImPlot::PlotLine(label.c_str(), xs.data(), ys.data(), static_cast<int>(xs.size()), spec);
    }
    ImPlot::EndPlot();
}

void BenchmarkRunnerPanel::draw_table() {
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                      ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY |
                                      ImGuiTableFlags_NoSavedSettings;
    if (!ImGui::BeginTable("##benchmark_rows", 9, flags, ImVec2(0.0F, -1.0F))) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("arch", ImGuiTableColumnFlags_WidthStretch, 1.2F);
    ImGui::TableSetupColumn("threads", ImGuiTableColumnFlags_WidthStretch, 1.0F);
    ImGui::TableSetupColumn("entities", ImGuiTableColumnFlags_WidthStretch, 1.2F);
    ImGui::TableSetupColumn("median ms", ImGuiTableColumnFlags_WidthStretch, 1.3F);
    ImGui::TableSetupColumn("p95 ms", ImGuiTableColumnFlags_WidthStretch, 1.3F);
    ImGui::TableSetupColumn("p99 ms", ImGuiTableColumnFlags_WidthStretch, 1.3F);
    ImGui::TableSetupColumn("max ms", ImGuiTableColumnFlags_WidthStretch, 1.3F);
    ImGui::TableSetupColumn("ns/entity", ImGuiTableColumnFlags_WidthStretch, 1.2F);
    ImGui::TableSetupColumn("B/entity", ImGuiTableColumnFlags_WidthStretch, 1.3F);
    ImGui::TableHeadersRow();
    for (const BenchmarkRow& row : rows_) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextUnformatted(architecture_labels[architecture_index(row.settings.architecture)]);
        ImGui::TableSetColumnIndex(1);
        ImGui::Text("%u", row.settings.threads);
        ImGui::TableSetColumnIndex(2);
        ImGui::Text("%u", row.settings.entities);
        ImGui::TableSetColumnIndex(3);
        ImGui::Text("%.4f", row.summary.median_ms);
        ImGui::TableSetColumnIndex(4);
        ImGui::Text("%.4f", row.summary.p95_ms);
        ImGui::TableSetColumnIndex(5);
        ImGui::Text("%.4f", row.summary.p99_ms);
        ImGui::TableSetColumnIndex(6);
        ImGui::Text("%.4f", row.summary.max_ms);
        ImGui::TableSetColumnIndex(7);
        ImGui::Text("%.2f", row.summary.ns_per_entity);
        ImGui::TableSetColumnIndex(8);
        ImGui::Text("%.1f", row.bytes_per_entity);
    }
    ImGui::EndTable();
}

void BenchmarkRunnerPanel::draw(bool* open, EditorModel& model) {
    if (ImGui::Begin("Benchmark Runner", open)) {
        report_transitions(model);
        refresh_rows();
        if (model.synthetic_timing) {
            ImGui::TextColored(theme::severity_color(core::LogSeverity::warn),
                               "capture mode: these results are synthetic and were not measured");
        } else {
            ImGui::TextColored(theme::muted_text(),
                               "runs in a background world; numbers are indicative while the editor renders");
        }
        draw_form();
        ImGui::Spacing();
        draw_run_controls(model);
        ImGui::Spacing();
        draw_plot();
        draw_table();
    }
    ImGui::End();
}

}
