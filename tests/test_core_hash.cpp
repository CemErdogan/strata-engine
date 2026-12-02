#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include <xxhash.h>

#include "strata/core/hash64.h"
#include "strata/core/integer_mix.h"
#include "strata/core/pcg32.h"

using namespace strata::core;

TEST_CASE("hash_bytes matches published XXH3 known answers") {
    CHECK(hash_bytes(nullptr, 0) == 0x2d06800538d394c2ULL);
    const std::string text = "strata";
    CHECK(hash_bytes(text.data(), text.size()) == XXH3_64bits(text.data(), text.size()));
    CHECK(hash_bytes(text.data(), text.size(), 77) ==
          XXH3_64bits_withSeed(text.data(), text.size(), 77));
    CHECK(hash_bytes(text.data(), text.size(), 77) != hash_bytes(text.data(), text.size(), 78));
}

TEST_CASE("streaming equals one-shot for every length and chunking") {
    Pcg32 rng(3, 3);
    std::vector<std::byte> data(5000);
    for (std::byte& byte : data) {
        byte = static_cast<std::byte>(rng.next_u32() & 0xffU);
    }
    for (std::size_t length : {0U, 1U, 3U, 8U, 16U, 17U, 128U, 129U, 240U, 241U, 1024U, 5000U}) {
        const std::uint64_t expected = hash_bytes(data.data(), length);
        for (std::size_t piece : {1U, 7U, 64U, 255U, 4096U}) {
            Hash64Stream stream;
            for (std::size_t offset = 0; offset < length; offset += piece) {
                stream.update(data.data() + offset, std::min(piece, length - offset));
            }
            REQUIRE(stream.digest() == expected);
        }
    }
}

TEST_CASE("streaming with a seed matches one-shot with the same seed") {
    const std::string text(1000, 'x');
    Hash64Stream stream(42);
    stream.update(text.data(), 500);
    stream.update(text.data() + 500, 500);
    CHECK(stream.digest() == hash_bytes(text.data(), text.size(), 42));
}

TEST_CASE("digest does not consume the stream and reset restarts it") {
    Hash64Stream stream;
    const std::uint32_t value = 0xdeadbeefU;
    stream.update_value(value);
    const std::uint64_t first = stream.digest();
    CHECK(stream.digest() == first);
    stream.update_value(value);
    CHECK(stream.digest() != first);
    stream.reset();
    stream.update_value(value);
    CHECK(stream.digest() == first);
    CHECK(first == hash_bytes(&value, sizeof(value)));
}

TEST_CASE("copied streams continue independently") {
    Hash64Stream original;
    original.update_value(std::uint64_t{1});
    Hash64Stream copy = original;
    original.update_value(std::uint64_t{2});
    copy.update_value(std::uint64_t{2});
    CHECK(original.digest() == copy.digest());
    copy.update_value(std::uint64_t{3});
    CHECK(original.digest() != copy.digest());
    Hash64Stream assigned;
    assigned = original;
    CHECK(assigned.digest() == original.digest());
}

TEST_CASE("span overloads agree with pointer overloads") {
    const std::vector<std::byte> bytes{std::byte{1}, std::byte{2}, std::byte{3}};
    Hash64Stream stream;
    stream.update(std::span<const std::byte>(bytes));
    CHECK(stream.digest() == hash_bytes(std::span<const std::byte>(bytes)));
    CHECK(stream.digest() == hash_bytes(bytes.data(), bytes.size()));
}

TEST_CASE("integer mixing is a bijection on a sample and combine is order sensitive") {
    CHECK(mix64(0) == 0);
    CHECK(mix64(1) != mix64(2));
    CHECK(combine64(1, 2) != combine64(2, 1));
    CHECK(combine64(1, 2) == combine64(1, 2));
}
