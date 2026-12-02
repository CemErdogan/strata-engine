#include <algorithm>
#include <execution>
#include <vector>

int main() {
    std::vector<int> values(8, 1);
    std::for_each(std::execution::par, values.begin(), values.end(), [](int& v) { v += 1; });
    return values[0] == 2 ? 0 : 1;
}
