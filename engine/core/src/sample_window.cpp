#include "strata/core/sample_window.h"

#include <algorithm>
#include <cmath>

namespace strata::core {

SampleWindow::SampleWindow(std::size_t capacity) : samples_(capacity == 0 ? 1 : capacity, 0.0) {}

void SampleWindow::push(double value) {
    samples_[head_] = value;
    head_ = (head_ + 1) % samples_.size();
    count_ = std::min(count_ + 1, samples_.size());
}

void SampleWindow::clear() {
    head_ = 0;
    count_ = 0;
}

double SampleWindow::latest() const noexcept {
    if (count_ == 0) {
        return 0.0;
    }
    return samples_[(head_ + samples_.size() - 1) % samples_.size()];
}

void SampleWindow::copy_oldest_first(std::vector<float>& out) const {
    out.clear();
    out.reserve(count_);
    const std::size_t first = (head_ + samples_.size() - count_) % samples_.size();
    for (std::size_t index = 0; index < count_; ++index) {
        out.push_back(static_cast<float>(samples_[(first + index) % samples_.size()]));
    }
}

double nearest_rank_percentile(const std::vector<double>& sorted_ascending, double fraction) noexcept {
    if (sorted_ascending.empty()) {
        return 0.0;
    }
    const double rank = std::ceil(fraction * static_cast<double>(sorted_ascending.size()));
    const std::size_t index = rank < 1.0 ? 0 : static_cast<std::size_t>(rank) - 1;
    return sorted_ascending[std::min(index, sorted_ascending.size() - 1)];
}

SampleSummary SampleWindow::summary() const {
    SampleSummary result;
    result.count = count_;
    if (count_ == 0) {
        return result;
    }
    std::vector<double> sorted;
    sorted.reserve(count_);
    const std::size_t first = (head_ + samples_.size() - count_) % samples_.size();
    double sum = 0.0;
    for (std::size_t index = 0; index < count_; ++index) {
        const double value = samples_[(first + index) % samples_.size()];
        sorted.push_back(value);
        sum += value;
    }
    std::sort(sorted.begin(), sorted.end());
    result.mean = sum / static_cast<double>(count_);
    result.p50 = nearest_rank_percentile(sorted, 0.50);
    result.p95 = nearest_rank_percentile(sorted, 0.95);
    result.p99 = nearest_rank_percentile(sorted, 0.99);
    result.max = sorted.back();
    return result;
}

}
