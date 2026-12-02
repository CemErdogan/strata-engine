#include "strata/core/logger.h"

#include <cstdio>

namespace strata::core {

void Logger::write(LogSeverity severity, std::string_view message) {
    if (!enabled(severity)) {
        return;
    }
    sink_->write(severity, message);
    if (echo_to_stderr_) {
        const std::string_view name = severity_name(severity);
        std::fprintf(stderr, "[%.*s] %.*s\n", static_cast<int>(name.size()), name.data(),
                     static_cast<int>(message.size()), message.data());
    }
}

}
