#include "strata/studio/benchmark_session.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <memory>
#include <system_error>
#include <utility>

#include "strata/core/info_json.h"
#include "strata/jobs/scheduler.h"

namespace strata::studio {
namespace {

std::vector<std::uint32_t> thread_sweep_for(sim::Architecture architecture, const std::vector<std::uint32_t>& threads) {
    if (architecture != sim::Architecture::strata) {
        return {1};
    }
    std::vector<std::uint32_t> sweep = threads.empty() ? std::vector<std::uint32_t>{1} : threads;
    std::sort(sweep.begin(), sweep.end());
    sweep.erase(std::unique(sweep.begin(), sweep.end()), sweep.end());
    return sweep;
}

}

std::expected<std::vector<sim::BenchSettings>, std::string> expand_benchmark_request(const BenchmarkRequest& request) {
    if (request.architectures.empty()) {
        return std::unexpected("select at least one architecture");
    }
    if (request.entities.empty()) {
        return std::unexpected("select at least one entity count");
    }
    if (request.measured_ticks == 0 || request.runs == 0) {
        return std::unexpected("ticks and runs must be at least 1");
    }
    for (const std::uint32_t threads : request.threads) {
        if (threads == 0 || threads > jobs::Scheduler::max_thread_count) {
            return std::unexpected(std::format("thread counts must be between 1 and {}", jobs::Scheduler::max_thread_count));
        }
    }
    std::vector<std::uint32_t> entities = request.entities;
    std::sort(entities.begin(), entities.end());
    entities.erase(std::unique(entities.begin(), entities.end()), entities.end());
    std::vector<sim::BenchSettings> sweep;
    for (const std::uint32_t count : entities) {
        if (count == 0) {
            return std::unexpected("entity counts must be at least 1");
        }
        for (const sim::Architecture architecture : request.architectures) {
            for (const std::uint32_t threads : thread_sweep_for(architecture, request.threads)) {
                sim::BenchSettings settings;
                settings.workload = request.workload;
                settings.architecture = architecture;
                settings.entities = count;
                settings.threads = threads;
                settings.warmup_ticks = request.warmup_ticks;
                settings.measured_ticks = request.measured_ticks;
                settings.runs = request.runs;
                settings.seed = request.seed;
                sweep.push_back(settings);
            }
        }
    }
    return sweep;
}

std::string benchmark_file_name(const sim::BenchSettings& settings) {
    return std::format("{}_{}_n{}_t{}.csv", workload_name(settings.workload), architecture_name(settings.architecture),
                       settings.entities, settings.threads);
}

BenchmarkSession::BenchmarkSession(sim::WorkloadFactory factory) : factory_(factory) {}

BenchmarkSession::~BenchmarkSession() {
    cancel();
    wait();
}

std::expected<void, std::string> BenchmarkSession::start(const BenchmarkRequest& request) {
    if (factory_ == nullptr) {
        return std::unexpected("no workload factory was supplied");
    }
    auto sweep = expand_benchmark_request(request);
    if (!sweep) {
        return std::unexpected(sweep.error());
    }
    if (progress().running) {
        return std::unexpected("a sweep is already running");
    }
    wait();
    {
        std::lock_guard lock(mutex_);
        results_.clear();
        progress_ = BenchmarkProgress{};
        progress_.running = true;
        progress_.total = sweep->size();
        ++generation_;
    }
    cancel_.store(false);
    worker_ = std::thread([this, configurations = std::move(*sweep)]() mutable { run_sweep(std::move(configurations)); });
    return {};
}

void BenchmarkSession::run_sweep(std::vector<sim::BenchSettings> sweep) {
    std::string failure;
    std::unique_ptr<jobs::ThreadPool> pool;
    for (const sim::BenchSettings& settings : sweep) {
        if (!pool || pool->thread_count() != settings.threads) {
            pool.reset();
            pool = std::make_unique<jobs::ThreadPool>(sim::bench_pool_options(settings.threads));
        }
        auto result = sim::run_bench(settings, factory_, *pool, &cancel_);
        if (!result) {
            failure = result.error();
            break;
        }
        std::lock_guard lock(mutex_);
        results_.push_back(std::make_shared<const sim::BenchResult>(std::move(*result)));
        ++progress_.completed;
        ++generation_;
    }
    std::lock_guard lock(mutex_);
    progress_.running = false;
    progress_.error = std::move(failure);
    ++generation_;
}

void BenchmarkSession::cancel() {
    cancel_.store(true);
}

void BenchmarkSession::wait() {
    if (worker_.joinable()) {
        worker_.join();
    }
}

void BenchmarkSession::load_results(std::vector<sim::BenchResult> results) {
    wait();
    std::lock_guard lock(mutex_);
    results_.clear();
    for (sim::BenchResult& result : results) {
        results_.push_back(std::make_shared<const sim::BenchResult>(std::move(result)));
    }
    progress_ = BenchmarkProgress{};
    progress_.completed = results_.size();
    progress_.total = results_.size();
    ++generation_;
}

void BenchmarkSession::clear() {
    load_results({});
}

BenchmarkProgress BenchmarkSession::progress() const {
    std::lock_guard lock(mutex_);
    return progress_;
}

std::uint64_t BenchmarkSession::generation() const {
    std::lock_guard lock(mutex_);
    return generation_;
}

std::vector<BenchmarkResultPtr> BenchmarkSession::results() const {
    std::lock_guard lock(mutex_);
    return results_;
}

std::expected<std::vector<std::string>, std::string> BenchmarkSession::export_csv(const std::string& directory) const {
    const std::vector<BenchmarkResultPtr> snapshot = results();
    if (snapshot.empty()) {
        return std::unexpected("there are no results to export");
    }
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) {
        return std::unexpected("cannot create '" + directory + "': " + error.message());
    }
    const std::string info = core::info_json();
    std::vector<std::string> written;
    for (const BenchmarkResultPtr& result : snapshot) {
        const std::string path = (std::filesystem::path(directory) / benchmark_file_name(result->settings)).string();
        if (auto status = sim::write_bench_csv(path, *result, info); !status) {
            return std::unexpected(status.error());
        }
        written.push_back(path);
    }
    return written;
}

}
