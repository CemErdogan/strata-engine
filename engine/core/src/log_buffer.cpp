#include "strata/core/log_buffer.h"

#include <utility>

namespace strata::core {

std::string_view severity_name(LogSeverity severity) noexcept {
    switch (severity) {
    case LogSeverity::trace:
        return "trace";
    case LogSeverity::debug:
        return "debug";
    case LogSeverity::info:
        return "info";
    case LogSeverity::warn:
        return "warn";
    case LogSeverity::error:
        return "error";
    }
    return "unknown";
}

LogBuffer::LogBuffer(std::size_t capacity) : capacity_(capacity == 0 ? 1 : capacity) {}

void LogBuffer::write(LogSeverity severity, std::string_view message) {
    const std::lock_guard<std::mutex> lock(mutex_);
    entries_.push_back(LogEntry{next_sequence_++, severity, std::string(message)});
    while (entries_.size() > capacity_) {
        entries_.pop_front();
    }
}

std::vector<LogEntry> LogBuffer::snapshot() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return std::vector<LogEntry>(entries_.begin(), entries_.end());
}

std::uint64_t LogBuffer::total_written() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return next_sequence_;
}

void LogBuffer::clear() {
    const std::lock_guard<std::mutex> lock(mutex_);
    entries_.clear();
}

}
