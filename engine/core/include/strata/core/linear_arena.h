#pragma once

#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

#include "strata/core/aligned_block.h"

namespace strata::core {

class LinearArena {
public:
    explicit LinearArena(std::size_t capacity_bytes);

    void* allocate(std::size_t size, std::size_t alignment) noexcept;

    template <typename T, typename... Args>
    T* create(Args&&... args) noexcept {
        static_assert(std::is_trivially_destructible_v<T>);
        void* memory = allocate(sizeof(T), alignof(T));
        if (memory == nullptr) {
            return nullptr;
        }
        return ::new (memory) T(std::forward<Args>(args)...);
    }

    template <typename T>
    T* allocate_array(std::size_t count) noexcept {
        static_assert(std::is_trivially_destructible_v<T>);
        if (count > capacity() / sizeof(T)) {
            return nullptr;
        }
        void* memory = allocate(sizeof(T) * count, alignof(T));
        if (memory == nullptr) {
            return nullptr;
        }
        T* first = static_cast<T*>(memory);
        for (std::size_t index = 0; index < count; ++index) {
            ::new (static_cast<void*>(first + index)) T();
        }
        return first;
    }

    std::size_t mark() const noexcept { return offset_; }
    void rewind(std::size_t marker) noexcept;
    void reset() noexcept { offset_ = 0; }

    std::size_t used() const noexcept { return offset_; }
    std::size_t capacity() const noexcept { return block_.size(); }
    std::size_t high_water_mark() const noexcept { return high_water_; }
    bool valid() const noexcept { return block_.valid(); }

private:
    AlignedBlock block_;
    std::size_t offset_ = 0;
    std::size_t high_water_ = 0;
};

}
