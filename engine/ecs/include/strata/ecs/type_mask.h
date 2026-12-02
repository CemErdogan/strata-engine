#pragma once

#include <array>
#include <cstdint>

#include "strata/core/assertion.h"
#include "strata/core/integer_mix.h"
#include "strata/ecs/component.h"

namespace strata::ecs {

class TypeMask {
public:
    constexpr void set(std::uint32_t id) noexcept {
        STRATA_ASSERT(id < max_type_ids);
        words_[id / 64U] |= std::uint64_t{1} << (id % 64U);
    }

    constexpr void reset(std::uint32_t id) noexcept {
        STRATA_ASSERT(id < max_type_ids);
        words_[id / 64U] &= ~(std::uint64_t{1} << (id % 64U));
    }

    constexpr bool test(std::uint32_t id) const noexcept {
        return id < max_type_ids && (words_[id / 64U] & (std::uint64_t{1} << (id % 64U))) != 0;
    }

    constexpr bool contains_all(const TypeMask& other) const noexcept {
        for (std::size_t word = 0; word < word_count; ++word) {
            if ((words_[word] & other.words_[word]) != other.words_[word]) {
                return false;
            }
        }
        return true;
    }

    constexpr bool intersects(const TypeMask& other) const noexcept {
        for (std::size_t word = 0; word < word_count; ++word) {
            if ((words_[word] & other.words_[word]) != 0) {
                return true;
            }
        }
        return false;
    }

    constexpr bool empty() const noexcept {
        for (const std::uint64_t word : words_) {
            if (word != 0) {
                return false;
            }
        }
        return true;
    }

    constexpr TypeMask intersection(const TypeMask& other) const noexcept {
        TypeMask result;
        for (std::size_t word = 0; word < word_count; ++word) {
            result.words_[word] = words_[word] & other.words_[word];
        }
        return result;
    }

    constexpr TypeMask& operator|=(const TypeMask& other) noexcept {
        for (std::size_t word = 0; word < word_count; ++word) {
            words_[word] |= other.words_[word];
        }
        return *this;
    }

    constexpr std::uint64_t hash() const noexcept {
        std::uint64_t value = 0;
        for (const std::uint64_t word : words_) {
            value = core::combine64(value, word);
        }
        return value;
    }

    friend constexpr bool operator==(const TypeMask&, const TypeMask&) = default;

private:
    static constexpr std::size_t word_count = max_type_ids / 64U;

    std::array<std::uint64_t, word_count> words_{};
};

struct TypeMaskHash {
    std::uint64_t operator()(const TypeMask& mask) const noexcept { return mask.hash(); }
};

}
