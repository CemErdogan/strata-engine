#include "strata/core/assertion.h"

#include <cstdio>
#include <cstdlib>

namespace strata::core {

void assertion_failed(const char* expression, const char* message, const char* file,
                      int line) noexcept {
    std::fprintf(stderr, "strata assertion failed: %s%s%s at %s:%d\n", expression,
                 message[0] == '\0' ? "" : " : ", message, file, line);
    std::fflush(stderr);
    std::abort();
}

}
