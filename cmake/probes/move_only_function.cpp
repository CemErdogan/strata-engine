#include <functional>
#include <memory>

int main() {
    auto owned = std::make_unique<int>(5);
    std::move_only_function<int()> function([captured = std::move(owned)] { return *captured; });
    return function() == 5 ? 0 : 1;
}
