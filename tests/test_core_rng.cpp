#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <set>
#include <vector>

#include "strata/core/pcg32.h"

using strata::core::Pcg32;

TEST_CASE("Pcg32 reproduces the reference sequence for seed 42 stream 54") {
    Pcg32 rng(42, 54);
    const std::array<std::uint32_t, 6> expected{0xa15c02b7U, 0x7b47f409U, 0xba1d3330U,
                                                0x83d2f293U, 0xbfa4784bU, 0xcbed606eU};
    for (std::uint32_t value : expected) {
        CHECK(rng.next_u32() == value);
    }
}

TEST_CASE("Pcg32 is usable in constant expressions") {
    constexpr std::uint32_t first = [] {
        Pcg32 rng(42, 54);
        return rng.next_u32();
    }();
    static_assert(first == 0xa15c02b7U);
    CHECK(first == 0xa15c02b7U);
}

TEST_CASE("identical seed and stream give identical output for many pairs") {
    for (std::uint64_t seed = 0; seed < 64; ++seed) {
        for (std::uint64_t stream = 0; stream < 8; ++stream) {
            Pcg32 a(seed * 0x9e3779b9ULL, stream);
            Pcg32 b(seed * 0x9e3779b9ULL, stream);
            for (int i = 0; i < 200; ++i) {
                REQUIRE(a.next_u32() == b.next_u32());
            }
            REQUIRE(a == b);
        }
    }
}

TEST_CASE("different streams and seeds give different output") {
    std::set<std::vector<std::uint32_t>> sequences;
    for (std::uint64_t seed = 0; seed < 16; ++seed) {
        for (std::uint64_t stream = 0; stream < 16; ++stream) {
            Pcg32 rng(seed, stream);
            std::vector<std::uint32_t> sequence;
            for (int i = 0; i < 8; ++i) {
                sequence.push_back(rng.next_u32());
            }
            sequences.insert(sequence);
        }
    }
    CHECK(sequences.size() == 256);
}

TEST_CASE("entity streams are keyed by seed, system id and entity id") {
    auto first_values = [](std::uint64_t seed, std::uint32_t system, std::uint32_t entity) {
        Pcg32 rng = Pcg32::for_entity(seed, system, entity);
        return std::array<std::uint32_t, 4>{rng.next_u32(), rng.next_u32(), rng.next_u32(),
                                            rng.next_u32()};
    };
    CHECK(first_values(5, 1, 2) == first_values(5, 1, 2));
    CHECK(first_values(5, 1, 2) != first_values(5, 2, 1));
    CHECK(first_values(5, 1, 2) != first_values(5, 1, 3));
    CHECK(first_values(5, 1, 2) != first_values(6, 1, 2));
    std::set<std::array<std::uint32_t, 4>> distinct;
    for (std::uint32_t system = 0; system < 8; ++system) {
        for (std::uint32_t entity = 0; entity < 512; ++entity) {
            distinct.insert(first_values(99, system, entity));
        }
    }
    CHECK(distinct.size() == 8 * 512);
}

TEST_CASE("entity streams do not depend on draw order across entities") {
    std::vector<std::uint32_t> in_order;
    for (std::uint32_t entity = 0; entity < 100; ++entity) {
        in_order.push_back(Pcg32::for_entity(3, 4, entity).next_u32());
    }
    std::vector<std::uint32_t> reversed(100);
    for (std::uint32_t entity = 100; entity > 0; --entity) {
        reversed[entity - 1] = Pcg32::for_entity(3, 4, entity - 1).next_u32();
    }
    CHECK(in_order == reversed);
}

TEST_CASE("split leaves the parent untouched and is deterministic") {
    Pcg32 parent(8, 8);
    const Pcg32 copy = parent;
    Pcg32 child_a = parent.split(1);
    Pcg32 child_b = parent.split(1);
    Pcg32 child_c = parent.split(2);
    CHECK(parent == copy);
    CHECK(child_a == child_b);
    CHECK(child_a.next_u32() != child_c.next_u32());
}

TEST_CASE("advance equals repeated stepping") {
    Pcg32 stepped(123, 456);
    Pcg32 jumped(123, 456);
    for (int i = 0; i < 1000; ++i) {
        stepped.next_u32();
    }
    jumped.advance(1000);
    CHECK(stepped == jumped);
    jumped.advance(0);
    CHECK(stepped == jumped);
}

TEST_CASE("bounded values stay in range and cover it") {
    Pcg32 rng(1, 1);
    std::array<int, 7> counts{};
    for (int i = 0; i < 70000; ++i) {
        const std::uint32_t value = rng.bounded(7);
        REQUIRE(value < 7);
        ++counts[value];
    }
    for (int count : counts) {
        CHECK(count > 9000);
        CHECK(count < 11000);
    }
    for (int i = 0; i < 100; ++i) {
        CHECK(rng.bounded(1) == 0);
    }
}

TEST_CASE("range_i32 handles negative bounds and the full range") {
    Pcg32 rng(5, 5);
    for (int i = 0; i < 10000; ++i) {
        const std::int32_t value = rng.range_i32(-3, 3);
        REQUIRE(value >= -3);
        REQUIRE(value <= 3);
    }
    CHECK(rng.range_i32(4, 4) == 4);
    rng.range_i32(INT32_MIN, INT32_MAX);
}

TEST_CASE("unit floats are in [0, 1) and have a sane mean") {
    Pcg32 rng(9, 9);
    double sum = 0.0;
    for (int i = 0; i < 100000; ++i) {
        const float value = rng.next_float();
        REQUIRE(value >= 0.0F);
        REQUIRE(value < 1.0F);
        sum += static_cast<double>(value);
    }
    const double mean = sum / 100000.0;
    CHECK(mean > 0.495);
    CHECK(mean < 0.505);
    for (int i = 0; i < 1000; ++i) {
        const float value = rng.next_float_range(-2.0F, 5.0F);
        REQUIRE(value >= -2.0F);
        REQUIRE(value < 5.0F);
    }
}

TEST_CASE("next_u64 combines two draws and bool covers both values") {
    Pcg32 a(2, 2);
    Pcg32 b(2, 2);
    const std::uint64_t high = a.next_u32();
    const std::uint64_t low = a.next_u32();
    CHECK(b.next_u64() == ((high << 32U) | low));
    int trues = 0;
    for (int i = 0; i < 1000; ++i) {
        trues += a.next_bool() ? 1 : 0;
    }
    CHECK(trues > 400);
    CHECK(trues < 600);
}
