#include "strata/sim/result_file.h"

#include <cstddef>
#include <cstdio>

namespace strata::sim {

void append_commented_lines(std::string& out, const std::string& text) {
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string::npos) {
            end = text.size();
        }
        out += "# ";
        out.append(text, start, end - start);
        out += '\n';
        start = end + 1;
    }
}

std::expected<void, std::string> write_text_file(const std::string& path, const std::string& text) {
    std::FILE* file = std::fopen(path.c_str(), "wb");
    if (file == nullptr) {
        return std::unexpected("cannot open '" + path + "' for writing");
    }
    const std::size_t written = std::fwrite(text.data(), 1, text.size(), file);
    const int closed = std::fclose(file);
    if (written != text.size() || closed != 0) {
        return std::unexpected("failed writing '" + path + "'");
    }
    return {};
}

}
