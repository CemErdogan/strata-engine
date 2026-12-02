#pragma once

namespace strata::core {

[[noreturn]] void assertion_failed(const char* expression, const char* message, const char* file,
                                   int line) noexcept;

}

#define STRATA_ASSERT(condition)                                                                   \
    (static_cast<bool>(condition)                                                                  \
         ? static_cast<void>(0)                                                                    \
         : ::strata::core::assertion_failed(#condition, "", __FILE__, __LINE__))

#define STRATA_ASSERT_MSG(condition, message)                                                      \
    (static_cast<bool>(condition)                                                                  \
         ? static_cast<void>(0)                                                                    \
         : ::strata::core::assertion_failed(#condition, message, __FILE__, __LINE__))

#define STRATA_UNREACHABLE(message)                                                                \
    ::strata::core::assertion_failed("unreachable", message, __FILE__, __LINE__)
