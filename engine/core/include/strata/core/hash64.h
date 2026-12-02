#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

namespace strata::core {

std::uint64_t hash_bytes(const void* data, std::size_t size, std::uint64_t seed = 0) noexcept;

inline std::uint64_t hash_bytes(std::span<const std::byte> bytes, std::uint64_t seed = 0) noexcept {
    return hash_bytes(bytes.data(), bytes.size(), seed);
}

class Hash64Stream {
public:
    explicit Hash64Stream(std::uint64_t seed = 0) noexcept;
    Hash64Stream(const Hash64Stream& other) noexcept;
    Hash64Stream& operator=(const Hash64Stream& other) noexcept;
    ~Hash64Stream() = default;

    void reset(std::uint64_t seed = 0) noexcept;
    void update(const void* data, std::size_t size) noexcept;

    void update(std::span<const std::byte> bytes) noexcept { update(bytes.data(), bytes.size()); }

    template <typename T>
    void update_value(const T& value) noexcept {
        static_assert(std::is_trivially_copyable_v<T>);
        update(&value, sizeof(T));
    }

    std::uint64_t digest() const noexcept;

private:
    static constexpr std::size_t state_bytes = 576;

    alignas(64) std::byte state_[state_bytes];
};

}
