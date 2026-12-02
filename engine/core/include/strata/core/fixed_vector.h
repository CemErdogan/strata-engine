#pragma once

#include <cstddef>
#include <memory>
#include <new>
#include <utility>

#include "strata/core/assertion.h"

namespace strata::core {

template <typename T, std::size_t Capacity>
class FixedVector {
    static_assert(Capacity > 0);

public:
    using value_type = T;
    using iterator = T*;
    using const_iterator = const T*;

    FixedVector() noexcept = default;

    FixedVector(const FixedVector& other) {
        for (const T& element : other) {
            emplace_back(element);
        }
    }

    FixedVector(FixedVector&& other) noexcept {
        for (T& element : other) {
            emplace_back(std::move(element));
        }
        other.clear();
    }

    FixedVector& operator=(const FixedVector& other) {
        if (this != &other) {
            clear();
            for (const T& element : other) {
                emplace_back(element);
            }
        }
        return *this;
    }

    FixedVector& operator=(FixedVector&& other) noexcept {
        if (this != &other) {
            clear();
            for (T& element : other) {
                emplace_back(std::move(element));
            }
            other.clear();
        }
        return *this;
    }

    ~FixedVector() { clear(); }

    static constexpr std::size_t capacity() noexcept { return Capacity; }
    std::size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return size_ == 0; }
    bool full() const noexcept { return size_ == Capacity; }

    T* data() noexcept { return size_ == 0 ? raw(0) : live(0); }
    const T* data() const noexcept { return size_ == 0 ? raw(0) : live(0); }

    T& operator[](std::size_t index) noexcept {
        STRATA_ASSERT(index < size_);
        return *live(index);
    }

    const T& operator[](std::size_t index) const noexcept {
        STRATA_ASSERT(index < size_);
        return *live(index);
    }

    T& front() noexcept { return (*this)[0]; }
    const T& front() const noexcept { return (*this)[0]; }
    T& back() noexcept { return (*this)[size_ - 1]; }
    const T& back() const noexcept { return (*this)[size_ - 1]; }

    iterator begin() noexcept { return data(); }
    iterator end() noexcept { return data() + size_; }
    const_iterator begin() const noexcept { return data(); }
    const_iterator end() const noexcept { return data() + size_; }

    template <typename... Args>
    T* try_emplace_back(Args&&... args) {
        if (full()) {
            return nullptr;
        }
        T* created = std::construct_at(raw(size_), std::forward<Args>(args)...);
        ++size_;
        return created;
    }

    template <typename... Args>
    T& emplace_back(Args&&... args) {
        T* created = try_emplace_back(std::forward<Args>(args)...);
        STRATA_ASSERT_MSG(created != nullptr, "fixed vector is full");
        return *created;
    }

    bool try_push_back(const T& value) { return try_emplace_back(value) != nullptr; }
    bool try_push_back(T&& value) { return try_emplace_back(std::move(value)) != nullptr; }

    void push_back(const T& value) { emplace_back(value); }
    void push_back(T&& value) { emplace_back(std::move(value)); }

    void pop_back() noexcept {
        STRATA_ASSERT(size_ > 0);
        --size_;
        std::destroy_at(live(size_));
    }

    void erase_at(std::size_t index) noexcept {
        STRATA_ASSERT(index < size_);
        for (std::size_t current = index; current + 1 < size_; ++current) {
            *live(current) = std::move(*live(current + 1));
        }
        pop_back();
    }

    void swap_erase_at(std::size_t index) noexcept {
        STRATA_ASSERT(index < size_);
        if (index + 1 != size_) {
            *live(index) = std::move(*live(size_ - 1));
        }
        pop_back();
    }

    void clear() noexcept {
        while (size_ > 0) {
            pop_back();
        }
    }

private:
    T* raw(std::size_t index) noexcept {
        return reinterpret_cast<T*>(storage_ + index * sizeof(T));
    }

    const T* raw(std::size_t index) const noexcept {
        return reinterpret_cast<const T*>(storage_ + index * sizeof(T));
    }

    T* live(std::size_t index) noexcept { return std::launder(raw(index)); }
    const T* live(std::size_t index) const noexcept { return std::launder(raw(index)); }

    alignas(T) std::byte storage_[sizeof(T) * Capacity];
    std::size_t size_ = 0;
};

}
