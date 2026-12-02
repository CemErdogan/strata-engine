#pragma once

#include <cstdint>

#include "strata/core/assertion.h"
#include "strata/core/integer_mix.h"

namespace strata::core {

class Pcg32 {
public:
    constexpr Pcg32() noexcept : Pcg32(0, 0) {}

    constexpr Pcg32(std::uint64_t seed, std::uint64_t stream) noexcept
        : state_(0), increment_((stream << 1U) | 1U) {
        step();
        state_ += seed;
        step();
    }

    static constexpr Pcg32 for_entity(std::uint64_t seed, std::uint32_t system_id,
                                      std::uint32_t entity_id) noexcept {
        const std::uint64_t key = combine64(combine64(seed, system_id), entity_id);
        return Pcg32(key, mix64(key ^ 0xda3e39cb94b95bdbULL));
    }

    constexpr Pcg32 split(std::uint64_t stream_id) const noexcept {
        return Pcg32(combine64(state_, stream_id), combine64(increment_, ~stream_id));
    }

    constexpr std::uint32_t next_u32() noexcept {
        const std::uint64_t old_state = state_;
        step();
        const std::uint32_t xorshifted =
            static_cast<std::uint32_t>(((old_state >> 18U) ^ old_state) >> 27U);
        const std::uint32_t rotation = static_cast<std::uint32_t>(old_state >> 59U);
        return (xorshifted >> rotation) | (xorshifted << ((0U - rotation) & 31U));
    }

    constexpr std::uint64_t next_u64() noexcept {
        const std::uint64_t high = next_u32();
        const std::uint64_t low = next_u32();
        return (high << 32U) | low;
    }

    constexpr std::uint32_t bounded(std::uint32_t bound) noexcept {
        STRATA_ASSERT(bound > 0);
        const std::uint32_t threshold = (0U - bound) % bound;
        for (;;) {
            const std::uint32_t value = next_u32();
            if (value >= threshold) {
                return value % bound;
            }
        }
    }

    constexpr std::int32_t range_i32(std::int32_t low, std::int32_t high_inclusive) noexcept {
        STRATA_ASSERT(low <= high_inclusive);
        const std::uint32_t span =
            static_cast<std::uint32_t>(high_inclusive) - static_cast<std::uint32_t>(low) + 1U;
        const std::uint32_t offset = span == 0U ? next_u32() : bounded(span);
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(low) + offset);
    }

    constexpr float next_float() noexcept {
        return static_cast<float>(next_u32() >> 8U) * (1.0F / 16777216.0F);
    }

    constexpr float next_float_range(float low, float high) noexcept {
        return low + (high - low) * next_float();
    }

    constexpr bool next_bool() noexcept { return (next_u32() & 1U) != 0U; }

    constexpr void advance(std::uint64_t delta) noexcept {
        std::uint64_t accumulated_multiplier = 1;
        std::uint64_t accumulated_increment = 0;
        std::uint64_t current_multiplier = multiplier;
        std::uint64_t current_increment = increment_;
        while (delta > 0) {
            if ((delta & 1U) != 0U) {
                accumulated_multiplier *= current_multiplier;
                accumulated_increment = accumulated_increment * current_multiplier + current_increment;
            }
            current_increment = (current_multiplier + 1U) * current_increment;
            current_multiplier *= current_multiplier;
            delta >>= 1U;
        }
        state_ = accumulated_multiplier * state_ + accumulated_increment;
    }

    constexpr std::uint64_t state() const noexcept { return state_; }
    constexpr std::uint64_t increment() const noexcept { return increment_; }

    friend constexpr bool operator==(const Pcg32&, const Pcg32&) = default;

private:
    static constexpr std::uint64_t multiplier = 6364136223846793005ULL;

    constexpr void step() noexcept { state_ = state_ * multiplier + increment_; }

    std::uint64_t state_;
    std::uint64_t increment_;
};

}
