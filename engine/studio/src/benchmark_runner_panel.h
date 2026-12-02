#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "editor_model.h"
#include "strata/sim/bench_runner.h"
#include "strata/studio/benchmark_session.h"

namespace strata::studio {

std::span<const sim::WorkloadId> benchmark_workload_choices() noexcept;

struct BenchmarkRow {
    sim::BenchSettings settings;
    sim::BenchSummary summary;
    double bytes_per_entity = 0.0;
};

class BenchmarkRunnerPanel {
public:
    explicit BenchmarkRunnerPanel(sim::WorkloadFactory factory, const std::vector<std::uint32_t>& thread_choices);

    void draw(bool* open, EditorModel& model);
    void load_capture_results(std::vector<sim::BenchResult> results);

private:
    void draw_form();
    void draw_run_controls(EditorModel& model);
    void draw_plot();
    void draw_table();
    void start_sweep(EditorModel& model);
    void export_results(EditorModel& model);
    void refresh_rows();
    void report_transitions(EditorModel& model);
    BenchmarkRequest build_request() const;

    BenchmarkSession session_;
    std::vector<BenchmarkRow> rows_;
    std::uint64_t seen_generation_ = ~0ULL;
    std::size_t workload_index_ = 1;
    std::array<bool, 3> architecture_enabled_{true, true, true};
    std::vector<std::uint32_t> entity_options_;
    std::vector<bool> entity_enabled_;
    std::vector<std::uint32_t> thread_options_;
    std::vector<bool> thread_enabled_;
    std::uint32_t warmup_ticks_ = 20;
    std::uint32_t measured_ticks_ = 100;
    std::uint32_t runs_ = 2;
    std::uint64_t seed_ = 1;
    std::string export_directory_ = "results/raw/panel";
    std::string status_;
    bool status_is_error_ = false;
    bool was_running_ = false;
};

}
