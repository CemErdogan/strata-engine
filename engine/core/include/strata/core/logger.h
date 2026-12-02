#pragma once

#include <atomic>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include "strata/core/log_buffer.h"

namespace strata::core {

class Logger {
public:
    explicit Logger(LogBuffer& sink, LogSeverity minimum = LogSeverity::info,
                    bool echo_to_stderr = false) noexcept
        : sink_(&sink), minimum_(minimum), echo_to_stderr_(echo_to_stderr) {}

    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    void set_minimum(LogSeverity minimum) noexcept {
        minimum_.store(minimum, std::memory_order_relaxed);
    }

    LogSeverity minimum() const noexcept { return minimum_.load(std::memory_order_relaxed); }

    bool enabled(LogSeverity severity) const noexcept { return severity >= minimum(); }

    void write(LogSeverity severity, std::string_view message);

    template <typename... Args>
    void log(LogSeverity severity, std::format_string<Args...> format, Args&&... args) {
        if (enabled(severity)) {
            write(severity, std::format(format, std::forward<Args>(args)...));
        }
    }

    template <typename... Args>
    void trace(std::format_string<Args...> format, Args&&... args) {
        this->log(LogSeverity::trace, format, std::forward<Args>(args)...);
    }

    template <typename... Args>
    void debug(std::format_string<Args...> format, Args&&... args) {
        this->log(LogSeverity::debug, format, std::forward<Args>(args)...);
    }

    template <typename... Args>
    void info(std::format_string<Args...> format, Args&&... args) {
        this->log(LogSeverity::info, format, std::forward<Args>(args)...);
    }

    template <typename... Args>
    void warn(std::format_string<Args...> format, Args&&... args) {
        this->log(LogSeverity::warn, format, std::forward<Args>(args)...);
    }

    template <typename... Args>
    void error(std::format_string<Args...> format, Args&&... args) {
        this->log(LogSeverity::error, format, std::forward<Args>(args)...);
    }

private:
    LogBuffer* sink_;
    std::atomic<LogSeverity> minimum_;
    bool echo_to_stderr_;
};

}
