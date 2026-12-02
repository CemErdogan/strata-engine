#pragma once

#include <array>

#include "strata/core/log_buffer.h"

namespace strata::studio {

class ConsolePanel {
public:
    void draw(bool* open, core::LogBuffer& log);

private:
    std::array<char, 128> filter_text_{};
    int minimum_severity_ = 0;
    bool follow_tail_ = true;
};

}
