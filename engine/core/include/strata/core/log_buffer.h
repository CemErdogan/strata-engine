#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace strata::core {

enum class LogSeverity : std::uint8_t { trace, debug, info, warn, error };

std::string_view severity_name(LogSeverity severity) noexcept;

struct LogEntry {
    std::uint64_t sequence = 0;
    LogSeverity severity = LogSeverity::info;
    std::string message;
};

class LogBuffer {
public:
    explicit LogBuffer(std::size_t capacity = 2048);

    void write(LogSeverity severity, std::string_view message);
    std::vector<LogEntry> snapshot() const;
    std::uint64_t total_written() const;
    void clear();

private:
    mutable std::mutex mutex_;
    std::deque<LogEntry> entries_;
    std::size_t capacity_;
    std::uint64_t next_sequence_ = 0;
};

}
