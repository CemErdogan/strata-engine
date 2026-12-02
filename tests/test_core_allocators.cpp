#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <set>
#include <vector>

#include "strata/core/aligned_block.h"
#include "strata/core/chunk_allocator.h"
#include "strata/core/linear_arena.h"
#include "strata/core/pool_allocator.h"
#include "strata/core/scratch_arena.h"
#include "strata/core/worker_scratch.h"

using namespace strata::core;

namespace {

bool aligned_to(const void* pointer, std::size_t alignment) {
    return reinterpret_cast<std::uintptr_t>(pointer) % alignment == 0;
}

}

TEST_CASE("AlignedBlock honours alignment and moves") {
    AlignedBlock block(1000, 256);
    REQUIRE(block.valid());
    CHECK(aligned_to(block.data(), 256));
    CHECK(block.size() == 1000);
    AlignedBlock moved = std::move(block);
    CHECK_FALSE(block.valid());
    CHECK(moved.valid());
    AlignedBlock empty;
    CHECK_FALSE(empty.valid());
    empty = std::move(moved);
    CHECK(empty.valid());
}

TEST_CASE("LinearArena allocates aligned memory in order") {
    LinearArena arena(256);
    CHECK(arena.capacity() == 256);
    void* first = arena.allocate(3, 1);
    void* second = arena.allocate(8, 8);
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    CHECK(aligned_to(second, 8));
    CHECK(static_cast<std::byte*>(second) > static_cast<std::byte*>(first));
    void* wide = arena.allocate(16, 64);
    REQUIRE(wide != nullptr);
    CHECK(aligned_to(wide, 64));
}

TEST_CASE("LinearArena exhaustion, exact fit, mark, rewind and reset") {
    LinearArena arena(64);
    CHECK(arena.allocate(64, 1) != nullptr);
    CHECK(arena.allocate(1, 1) == nullptr);
    CHECK(arena.used() == 64);
    arena.reset();
    CHECK(arena.used() == 0);
    CHECK(arena.high_water_mark() == 64);
    CHECK(arena.allocate(65, 1) == nullptr);
    CHECK(arena.allocate(~static_cast<std::size_t>(0), 1) == nullptr);
    const std::size_t marker = arena.mark();
    void* a = arena.allocate(16, 8);
    arena.rewind(marker);
    void* b = arena.allocate(16, 8);
    CHECK(a == b);
}

TEST_CASE("LinearArena typed creation") {
    struct Pod {
        int a;
        double b;
    };
    LinearArena arena(256);
    Pod* pod = arena.create<Pod>(Pod{3, 4.5});
    REQUIRE(pod != nullptr);
    CHECK(pod->a == 3);
    CHECK(aligned_to(pod, alignof(Pod)));
    std::uint32_t* array = arena.allocate_array<std::uint32_t>(10);
    REQUIRE(array != nullptr);
    for (int i = 0; i < 10; ++i) {
        CHECK(array[i] == 0);
    }
    CHECK(arena.allocate_array<std::uint64_t>(1000) == nullptr);
    CHECK(arena.allocate_array<std::uint64_t>(~static_cast<std::size_t>(0)) == nullptr);
}

TEST_CASE("ScratchArena scope rewinds on exit") {
    ScratchArena scratch(128);
    scratch.arena().allocate(10, 1);
    const std::size_t before = scratch.arena().used();
    {
        ScratchArena::Scope scope(scratch);
        scratch.arena().allocate(50, 1);
        CHECK(scratch.arena().used() > before);
    }
    CHECK(scratch.arena().used() == before);
    CHECK(aligned_to(&scratch, 64));
}

TEST_CASE("WorkerScratch gives each worker an independent arena") {
    WorkerScratch workers(4, 256);
    CHECK(workers.worker_count() == 4);
    workers.for_worker(1).arena().allocate(100, 1);
    CHECK(workers.for_worker(0).arena().used() == 0);
    CHECK(workers.for_worker(1).arena().used() == 100);
    CHECK(&workers.for_worker(0) != &workers.for_worker(1));
    workers.reset_all();
    CHECK(workers.for_worker(1).arena().used() == 0);
}

TEST_CASE("PoolAllocator hands out every block once, then reports exhaustion") {
    PoolAllocator pool(24, 16, 5);
    CHECK(pool.capacity() == 5);
    CHECK(pool.block_size() == 32);
    std::set<void*> seen;
    for (int i = 0; i < 5; ++i) {
        void* block = pool.allocate();
        REQUIRE(block != nullptr);
        CHECK(aligned_to(block, 16));
        CHECK(pool.owns(block));
        seen.insert(block);
    }
    CHECK(seen.size() == 5);
    CHECK(pool.full());
    CHECK(pool.allocate() == nullptr);
    CHECK(pool.live_count() == 5);
}

TEST_CASE("PoolAllocator reuses freed blocks last in first out") {
    PoolAllocator pool(8, 8, 3);
    void* a = pool.allocate();
    void* b = pool.allocate();
    pool.deallocate(a);
    pool.deallocate(b);
    CHECK(pool.live_count() == 0);
    CHECK(pool.allocate() == b);
    CHECK(pool.allocate() == a);
    int outside = 0;
    CHECK_FALSE(pool.owns(&outside));
    CHECK_FALSE(pool.owns(static_cast<std::byte*>(a) + 1));
}

TEST_CASE("PoolAllocator tiny blocks are padded to hold the free list link") {
    PoolAllocator pool(1, 1, 4);
    CHECK(pool.block_size() >= sizeof(std::uint32_t));
    std::vector<void*> blocks;
    for (int i = 0; i < 4; ++i) {
        blocks.push_back(pool.allocate());
    }
    for (void* block : blocks) {
        pool.deallocate(block);
    }
    for (int i = 0; i < 4; ++i) {
        CHECK(pool.allocate() != nullptr);
    }
}

TEST_CASE("ChunkAllocator returns 16 KiB aligned chunks") {
    ChunkAllocator allocator(4);
    std::byte* chunk = allocator.allocate();
    REQUIRE(chunk != nullptr);
    CHECK(aligned_to(chunk, chunk_size_bytes));
    CHECK(chunk_size_bytes == 16384);
    CHECK(allocator.owns(chunk));
    CHECK(allocator.total_chunks() == 4);
    CHECK(allocator.live_chunks() == 1);
    for (std::size_t i = 0; i < chunk_size_bytes; ++i) {
        chunk[i] = static_cast<std::byte>(i & 0xff);
    }
    allocator.release(chunk);
    CHECK(allocator.live_chunks() == 0);
}

TEST_CASE("ChunkAllocator grows by slabs and reuses released chunks") {
    ChunkAllocator allocator(2);
    std::vector<std::byte*> chunks;
    for (int i = 0; i < 5; ++i) {
        chunks.push_back(allocator.allocate());
        REQUIRE(chunks.back() != nullptr);
        CHECK(aligned_to(chunks.back(), chunk_size_bytes));
    }
    CHECK(allocator.slab_count() == 3);
    CHECK(allocator.total_chunks() == 6);
    CHECK(allocator.free_chunks() == 1);
    std::set<std::byte*> unique(chunks.begin(), chunks.end());
    CHECK(unique.size() == 5);
    std::byte* released = chunks[2];
    allocator.release(released);
    CHECK(allocator.allocate() == released);
    CHECK_FALSE(allocator.owns(chunks[0] + 1));
}

TEST_CASE("ChunkAllocator respects a maximum and recovers after release") {
    ChunkAllocator allocator(4, 6);
    std::vector<std::byte*> chunks;
    for (int i = 0; i < 6; ++i) {
        chunks.push_back(allocator.allocate());
        REQUIRE(chunks.back() != nullptr);
    }
    CHECK(allocator.total_chunks() == 6);
    CHECK(allocator.allocate() == nullptr);
    allocator.release(chunks.back());
    CHECK(allocator.allocate() == chunks.back());
}

TEST_CASE("ChunkAllocator hands out a fresh slab front to back") {
    ChunkAllocator allocator(4);
    std::byte* first = allocator.allocate();
    std::byte* second = allocator.allocate();
    std::byte* third = allocator.allocate();
    CHECK(second == first + chunk_size_bytes);
    CHECK(third == second + chunk_size_bytes);
    allocator.release(first);
    allocator.release(third);
    CHECK(allocator.allocate() == third);
    CHECK(allocator.allocate() == first);
}
