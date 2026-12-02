#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "strata/core/fixed_vector.h"
#include "strata/core/hash_map.h"
#include "strata/core/pcg32.h"
#include "strata/core/slot_map.h"

using namespace strata::core;

namespace {

struct Tracked {
    static inline int alive = 0;
    int value;
    explicit Tracked(int v) : value(v) { ++alive; }
    Tracked(const Tracked& other) : value(other.value) { ++alive; }
    Tracked(Tracked&& other) noexcept : value(other.value) { ++alive; }
    Tracked& operator=(const Tracked&) = default;
    Tracked& operator=(Tracked&&) noexcept = default;
    ~Tracked() { --alive; }
};

}

TEST_CASE("FixedVector push, pop, index and capacity limits") {
    FixedVector<int, 3> vector;
    CHECK(vector.empty());
    CHECK(vector.capacity() == 3);
    CHECK(vector.try_push_back(1));
    CHECK(vector.try_push_back(2));
    vector.push_back(3);
    CHECK(vector.full());
    CHECK_FALSE(vector.try_push_back(4));
    CHECK(vector.try_emplace_back(5) == nullptr);
    CHECK(vector.size() == 3);
    CHECK(vector.front() == 1);
    CHECK(vector.back() == 3);
    CHECK(vector[1] == 2);
    vector.pop_back();
    CHECK(vector.size() == 2);
    CHECK(vector.try_push_back(9));
    CHECK(vector.back() == 9);
    int sum = 0;
    for (int value : vector) {
        sum += value;
    }
    CHECK(sum == 12);
}

TEST_CASE("FixedVector erase preserves order or swaps with the last element") {
    FixedVector<int, 8> vector;
    for (int i = 0; i < 6; ++i) {
        vector.push_back(i);
    }
    vector.erase_at(1);
    CHECK(std::vector<int>(vector.begin(), vector.end()) == std::vector<int>{0, 2, 3, 4, 5});
    vector.swap_erase_at(0);
    CHECK(std::vector<int>(vector.begin(), vector.end()) == std::vector<int>{5, 2, 3, 4});
    vector.swap_erase_at(3);
    CHECK(std::vector<int>(vector.begin(), vector.end()) == std::vector<int>{5, 2, 3});
    vector.clear();
    CHECK(vector.empty());
    CHECK(vector.begin() == vector.end());
}

TEST_CASE("FixedVector manages non-trivial element lifetimes") {
    REQUIRE(Tracked::alive == 0);
    {
        FixedVector<Tracked, 4> vector;
        vector.emplace_back(1);
        vector.emplace_back(2);
        vector.emplace_back(3);
        CHECK(Tracked::alive == 3);
        FixedVector<Tracked, 4> copy = vector;
        CHECK(Tracked::alive == 6);
        FixedVector<Tracked, 4> moved = std::move(copy);
        CHECK(copy.empty());
        CHECK(Tracked::alive == 6);
        CHECK(moved[2].value == 3);
        vector.pop_back();
        CHECK(Tracked::alive == 5);
        moved = vector;
        CHECK(moved.size() == 2);
        CHECK(Tracked::alive == 4);
    }
    CHECK(Tracked::alive == 0);
}

TEST_CASE("FixedVector holds move-only types") {
    FixedVector<std::unique_ptr<int>, 2> vector;
    vector.push_back(std::make_unique<int>(7));
    FixedVector<std::unique_ptr<int>, 2> moved = std::move(vector);
    REQUIRE(moved.size() == 1);
    CHECK(*moved[0] == 7);
    CHECK(vector.empty());
}

TEST_CASE("SlotMap insert, lookup and erase") {
    SlotMap<int> map;
    CHECK(map.empty());
    const SlotHandle a = map.insert(10);
    const SlotHandle b = map.insert(20);
    const SlotHandle c = map.insert(30);
    CHECK(map.size() == 3);
    CHECK(*map.get(b) == 20);
    CHECK(map.erase(b));
    CHECK_FALSE(map.erase(b));
    CHECK(map.get(b) == nullptr);
    CHECK_FALSE(map.contains(b));
    CHECK(*map.get(a) == 10);
    CHECK(*map.get(c) == 30);
    CHECK(map.size() == 2);
    CHECK(map.get(null_slot_handle) == nullptr);
    CHECK(map.get(SlotHandle{999, 0}) == nullptr);
}

TEST_CASE("SlotMap generation prevents stale handles from aliasing reused slots") {
    SlotMap<std::string> map;
    const SlotHandle first = map.insert("first");
    map.erase(first);
    const SlotHandle second = map.insert("second");
    CHECK(second.index == first.index);
    CHECK(second.generation == first.generation + 1);
    CHECK(map.get(first) == nullptr);
    CHECK(*map.get(second) == "second");
    map.erase(second);
    const SlotHandle third = map.insert("third");
    CHECK(third.index == first.index);
    CHECK(third.generation == first.generation + 2);
}

TEST_CASE("SlotMap dense iteration order after erase is swap with last") {
    SlotMap<int> map;
    std::vector<SlotHandle> handles;
    for (int i = 0; i < 5; ++i) {
        handles.push_back(map.insert(i));
    }
    map.erase(handles[1]);
    std::vector<int> values(map.values().begin(), map.values().end());
    CHECK(values == std::vector<int>{0, 4, 2, 3});
    CHECK(map.handle_at(1) == handles[4]);
    CHECK(*map.get(handles[4]) == 4);
    map.erase(handles[3]);
    values.assign(map.values().begin(), map.values().end());
    CHECK(values == std::vector<int>{0, 4, 2});
    const SlotHandle reused = map.insert(99);
    CHECK(reused.index == handles[3].index);
    CHECK(map.values().back() == 99);
}

TEST_CASE("SlotMap clear invalidates every handle and keeps slots reusable") {
    SlotMap<int> map;
    std::vector<SlotHandle> handles;
    for (int i = 0; i < 10; ++i) {
        handles.push_back(map.insert(i));
    }
    map.clear();
    CHECK(map.empty());
    for (const SlotHandle& handle : handles) {
        CHECK(map.get(handle) == nullptr);
    }
    const SlotHandle fresh = map.insert(1);
    CHECK(fresh.index < 10);
    CHECK(*map.get(fresh) == 1);
}

TEST_CASE("HashMap basic operations") {
    HashMap<std::uint32_t, int> map;
    CHECK(map.empty());
    CHECK(map.find(1) == nullptr);
    CHECK_FALSE(map.erase(1));
    auto first = map.insert(1, 100);
    CHECK(first.inserted);
    auto again = map.insert(1, 200);
    CHECK_FALSE(again.inserted);
    CHECK(*again.value == 100);
    map.insert_or_assign(1, 300);
    map.insert_or_assign(2, 400);
    CHECK(*map.find(1) == 300);
    CHECK(*map.find(2) == 400);
    CHECK(map.contains(2));
    CHECK(map.size() == 2);
    CHECK(map.erase(1));
    CHECK_FALSE(map.contains(1));
    CHECK(map.size() == 1);
    map.clear();
    CHECK(map.empty());
    CHECK(map.find(2) == nullptr);
    map.insert(5, 1);
    CHECK(*map.find(5) == 1);
}

TEST_CASE("HashMap grows and rehashes while keeping insertion order") {
    HashMap<std::uint64_t, std::uint64_t> map;
    const std::size_t initial_table = 8;
    for (std::uint64_t i = 0; i < 1000; ++i) {
        map.insert(i * 7919, i);
    }
    CHECK(map.table_size() > initial_table);
    CHECK(map.size() == 1000);
    std::uint64_t expected = 0;
    for (const auto& entry : map) {
        CHECK(entry.key == expected * 7919);
        CHECK(entry.value == expected);
        ++expected;
    }
    for (std::uint64_t i = 0; i < 1000; ++i) {
        REQUIRE(map.find(i * 7919) != nullptr);
    }
    CHECK(map.table_size() * 3 >= map.size() * 4);
}

TEST_CASE("HashMap iteration order after erase is swap with last") {
    HashMap<int, int> map;
    for (int i = 0; i < 6; ++i) {
        map.insert(i, i * 10);
    }
    map.erase(1);
    std::vector<int> keys;
    for (const auto& entry : map) {
        keys.push_back(entry.key);
    }
    CHECK(keys == std::vector<int>{0, 5, 2, 3, 4});
    map.erase(5);
    map.erase(4);
    keys.clear();
    for (const auto& entry : map) {
        keys.push_back(entry.key);
    }
    CHECK(keys == std::vector<int>{0, 3, 2});
    CHECK(*map.find(3) == 30);
}

TEST_CASE("HashMap survives colliding keys and erase in probe chains") {
    struct ConstantHash {
        std::uint64_t operator()(int) const noexcept { return 5; }
    };
    HashMap<int, int, ConstantHash> map;
    for (int i = 0; i < 20; ++i) {
        map.insert(i, i);
    }
    for (int i = 0; i < 20; i += 2) {
        CHECK(map.erase(i));
    }
    for (int i = 0; i < 20; ++i) {
        CHECK(map.contains(i) == (i % 2 == 1));
    }
    for (int i = 1; i < 20; i += 2) {
        CHECK(*map.find(i) == i);
    }
}

TEST_CASE("HashMap reserve prevents rehash during inserts") {
    HashMap<int, int> map;
    map.reserve(100);
    const std::size_t table = map.table_size();
    for (int i = 0; i < 100; ++i) {
        map.insert(i, i);
    }
    CHECK(map.table_size() == table);
}

namespace {

std::vector<std::uint32_t> keys_in_order(const HashMap<std::uint32_t, std::uint32_t>& map) {
    std::vector<std::uint32_t> keys;
    for (const auto& entry : map) {
        keys.push_back(entry.key);
    }
    return keys;
}

}

TEST_CASE("HashMap iterates in insertion order and swaps the last entry into an erased slot") {
    HashMap<std::uint32_t, std::uint32_t> map;
    for (const std::uint32_t key : {5U, 3U, 9U, 1U, 7U}) {
        map.insert(key, key * 10);
    }
    CHECK(keys_in_order(map) == std::vector<std::uint32_t>{5, 3, 9, 1, 7});
    CHECK(map.erase(3));
    CHECK(keys_in_order(map) == std::vector<std::uint32_t>{5, 7, 9, 1});
    CHECK(map.erase(5));
    CHECK(keys_in_order(map) == std::vector<std::uint32_t>{1, 7, 9});
    CHECK(map.erase(9));
    CHECK(keys_in_order(map) == std::vector<std::uint32_t>{1, 7});
    map.insert(4, 40);
    map.insert(2, 20);
    map.insert_or_assign(7, 70);
    CHECK(keys_in_order(map) == std::vector<std::uint32_t>{1, 7, 4, 2});
    CHECK(*map.find(7) == 70);
    CHECK(*map.find(1) == 10);
}

TEST_CASE("HashMap keeps the exact entry order across erase followed by growth") {
    HashMap<std::uint32_t, std::uint32_t> map;
    for (std::uint32_t key = 1; key <= 6; ++key) {
        map.insert(key, key);
    }
    const std::size_t table_before = map.table_size();
    CHECK(map.erase(2));
    CHECK(map.erase(5));
    CHECK(keys_in_order(map) == std::vector<std::uint32_t>{1, 6, 3, 4});
    for (std::uint32_t key = 10; key <= 20; ++key) {
        map.insert(key, key);
    }
    CHECK(map.table_size() > table_before);
    CHECK(keys_in_order(map) ==
          std::vector<std::uint32_t>{1, 6, 3, 4, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20});
    for (const std::uint32_t key : keys_in_order(map)) {
        CHECK(*map.find(key) == key);
    }
    CHECK(map.erase(1));
    CHECK(keys_in_order(map) ==
          std::vector<std::uint32_t>{20, 6, 3, 4, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19});
}

TEST_CASE("HashMap matches std::unordered_map under random operations") {
    HashMap<std::uint32_t, std::uint64_t> map;
    std::unordered_map<std::uint32_t, std::uint64_t> model;
    Pcg32 rng(2024, 1);
    for (int step = 0; step < 100000; ++step) {
        const std::uint32_t key = rng.bounded(2000);
        const std::uint64_t value = rng.next_u64();
        switch (rng.bounded(5)) {
        case 0:
        case 1: {
            const auto result = map.insert(key, value);
            const bool model_inserted = model.emplace(key, value).second;
            REQUIRE(result.inserted == model_inserted);
            break;
        }
        case 2:
            map.insert_or_assign(key, value);
            model[key] = value;
            break;
        case 3:
            REQUIRE(map.erase(key) == (model.erase(key) == 1));
            break;
        default: {
            const std::uint64_t* found = map.find(key);
            const auto it = model.find(key);
            REQUIRE((found != nullptr) == (it != model.end()));
            if (found != nullptr) {
                REQUIRE(*found == it->second);
            }
            break;
        }
        }
        REQUIRE(map.size() == model.size());
    }
    for (const auto& entry : map) {
        REQUIRE(model.at(entry.key) == entry.value);
    }
}

TEST_CASE("SlotMap matches a std::map model under random operations") {
    SlotMap<std::uint64_t> map;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint64_t> model;
    std::vector<SlotHandle> issued;
    Pcg32 rng(77, 9);
    for (int step = 0; step < 100000; ++step) {
        const std::uint32_t action = rng.bounded(4);
        if (action < 2 || issued.empty()) {
            const std::uint64_t value = rng.next_u64();
            const SlotHandle handle = map.insert(value);
            const auto key = std::make_pair(handle.index, handle.generation);
            REQUIRE(model.emplace(key, value).second);
            issued.push_back(handle);
        } else {
            const SlotHandle handle = issued[rng.bounded(static_cast<std::uint32_t>(issued.size()))];
            const auto key = std::make_pair(handle.index, handle.generation);
            const auto it = model.find(key);
            if (action == 2) {
                REQUIRE(map.erase(handle) == (it != model.end()));
                if (it != model.end()) {
                    model.erase(it);
                }
            } else {
                const std::uint64_t* found = map.get(handle);
                REQUIRE((found != nullptr) == (it != model.end()));
                if (found != nullptr) {
                    REQUIRE(*found == it->second);
                }
            }
        }
        REQUIRE(map.size() == model.size());
    }
    for (std::size_t dense = 0; dense < map.size(); ++dense) {
        const SlotHandle handle = map.handle_at(dense);
        REQUIRE(model.at(std::make_pair(handle.index, handle.generation)) == map.values()[dense]);
    }
}
