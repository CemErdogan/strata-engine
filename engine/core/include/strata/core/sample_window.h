#pragma once

#include <cstddef>
#include <vector>

namespace strata::core {

struct SampleSummary {
    std::size_t count = 0;
    double mean = 0.0;
    double p50 = 0.0;
    double p95 = 0.0;
    double p99 = 0.0;
    double max = 0.0;
};

class SampleWindow {
public:
    explicit SampleWindow(std::size_t capacity);

    void push(double value);
    void clear();
    std::size_t size() const noexcept { return count_; }
    std::size_t capacity() const noexcept { return samples_.size(); }
    double latest() const noexcept;
    void copy_oldest_first(std::vector<float>& out) const;
    SampleSummary summary() const;

private:
    std::vector<double> samples_;
    std::size_t head_ = 0;
    std::size_t count_ = 0;
};

double nearest_rank_percentile(const std::vector<double>& sorted_ascending, double fraction) noexcept;

}
