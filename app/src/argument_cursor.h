#pragma once

#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <string_view>

namespace strata::app {

class ArgumentCursor {
public:
    explicit ArgumentCursor(std::span<const std::string_view> arguments) : arguments_(arguments) {}

    bool done() const { return index_ >= arguments_.size(); }
    std::string_view next() { return arguments_[index_++]; }

    std::expected<std::string_view, std::string> value_for(std::string_view option) {
        if (done()) {
            return std::unexpected("option '" + std::string(option) + "' requires a value");
        }
        return next();
    }

private:
    std::span<const std::string_view> arguments_;
    std::size_t index_ = 0;
};

}
