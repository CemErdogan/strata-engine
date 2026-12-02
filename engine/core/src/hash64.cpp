#include "strata/core/hash64.h"

#define XXH_STATIC_LINKING_ONLY
#include <xxhash.h>

namespace strata::core {

static_assert(sizeof(XXH3_state_t) <= 576);
static_assert(alignof(XXH3_state_t) <= 64);

namespace {

XXH3_state_t* as_state(std::byte* storage) noexcept {
    return reinterpret_cast<XXH3_state_t*>(storage);
}

const XXH3_state_t* as_state(const std::byte* storage) noexcept {
    return reinterpret_cast<const XXH3_state_t*>(storage);
}

}

std::uint64_t hash_bytes(const void* data, std::size_t size, std::uint64_t seed) noexcept {
    return XXH3_64bits_withSeed(data, size, seed);
}

Hash64Stream::Hash64Stream(std::uint64_t seed) noexcept { reset(seed); }

Hash64Stream::Hash64Stream(const Hash64Stream& other) noexcept {
    XXH3_INITSTATE(as_state(state_));
    XXH3_copyState(as_state(state_), as_state(other.state_));
}

Hash64Stream& Hash64Stream::operator=(const Hash64Stream& other) noexcept {
    if (this != &other) {
        XXH3_copyState(as_state(state_), as_state(other.state_));
    }
    return *this;
}

void Hash64Stream::reset(std::uint64_t seed) noexcept {
    XXH3_INITSTATE(as_state(state_));
    XXH3_64bits_reset_withSeed(as_state(state_), seed);
}

void Hash64Stream::update(const void* data, std::size_t size) noexcept {
    XXH3_64bits_update(as_state(state_), data, size);
}

std::uint64_t Hash64Stream::digest() const noexcept { return XXH3_64bits_digest(as_state(state_)); }

}
