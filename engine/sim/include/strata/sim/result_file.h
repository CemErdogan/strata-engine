#pragma once

#include <expected>
#include <string>

namespace strata::sim {

void append_commented_lines(std::string& out, const std::string& text);
std::expected<void, std::string> write_text_file(const std::string& path, const std::string& text);

}
