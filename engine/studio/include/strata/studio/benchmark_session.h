#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "strata/sim/bench_runner.h"
#include "strata/sim/workload.h"

namespace strata::studio {

struct BenchmarkRequest {
    sim::WorkloadId workload = sim::WorkloadId::w2_particles;
    std::vector<sim::Architecture> architectures;
    std::vector<std::uint32_t> entities;
    std::vector<std::uint32_t> threads;
    std::uint32_t warmup_ticks = 20;
    std::uint32_t measured_ticks = 100;
    std::uint32_t runs = 2;
    std::uint64_t seed = 1;
};

struct BenchmarkProgress {
    bool running = false;
    std::size_t completed = 0;
    std::size_t total = 0;
    std::string error;
};

using BenchmarkResultPtr = std::shared_ptr<const sim::BenchResult>;

std::expected<std::vector<sim::BenchSettings>, std::string> expand_benchmark_request(const BenchmarkRequest& request);
std::string benchmark_file_name(const sim::BenchSettings& settings);

class BenchmarkSession {
public:
    explicit BenchmarkSession(sim::WorkloadFactory factory);
    ~BenchmarkSession();
    BenchmarkSession(const BenchmarkSession&) = delete;
    BenchmarkSession& operator=(const BenchmarkSession&) = delete;

    bool can_run() const noexcept { return factory_ != nullptr; }
    std::expected<void, std::string> start(const BenchmarkRequest& request);
    void cancel();
    void wait();
    void load_results(std::vector<sim::BenchResult> results);
    void clear();

    BenchmarkProgress progress() const;
    std::uint64_t generation() const;
    std::vector<BenchmarkResultPtr> results() const;
    std::expected<std::vector<std::string>, std::string> export_csv(const std::string& directory) const;

private:
    void run_sweep(std::vector<sim::BenchSettings> sweep);

    sim::WorkloadFactory factory_;
    mutable std::mutex mutex_;
    std::vector<BenchmarkResultPtr> results_;
    BenchmarkProgress progress_;
    std::uint64_t generation_ = 0;
    std::atomic<bool> cancel_{false};
    std::thread worker_;
};

}
