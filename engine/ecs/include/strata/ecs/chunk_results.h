#pragma once

#include <cstddef>
#include <utility>
#include <vector>

#include "strata/core/assertion.h"

namespace strata::ecs {

inline constexpr std::size_t worker_slot_alignment = 64;

template <typename T>
class ChunkPartials {
public:
    void reset(std::size_t chunk_count, const T& identity) {
        slots_.assign(chunk_count, Slot{identity});
    }

    std::size_t size() const noexcept { return slots_.size(); }

    T& operator[](std::size_t ordinal) noexcept {
        STRATA_ASSERT(ordinal < slots_.size());
        return slots_[ordinal].value;
    }

    const T& operator[](std::size_t ordinal) const noexcept {
        STRATA_ASSERT(ordinal < slots_.size());
        return slots_[ordinal].value;
    }

    template <typename Combine>
    T fold_in_chunk_order(T initial, Combine&& combine) const {
        for (const Slot& slot : slots_) {
            initial = combine(std::move(initial), slot.value);
        }
        return initial;
    }

    void reset_workers(std::size_t worker_count, const T& identity) {
        worker_slots_.assign(worker_count, WorkerSlot{identity});
    }

    std::size_t worker_count() const noexcept { return worker_slots_.size(); }

    T& worker(std::size_t worker_index) noexcept {
        STRATA_ASSERT(worker_index < worker_slots_.size());
        return worker_slots_[worker_index].value;
    }

    template <typename Combine>
    T fold_in_worker_order(T initial, Combine&& combine) const {
        for (const WorkerSlot& slot : worker_slots_) {
            initial = combine(std::move(initial), slot.value);
        }
        return initial;
    }

private:
    struct Slot {
        T value;
    };

    struct alignas(worker_slot_alignment) WorkerSlot {
        T value;
    };

    std::vector<Slot> slots_;
    std::vector<WorkerSlot> worker_slots_;
};

template <typename T>
class ChunkOutputs {
public:
    void reset(std::size_t chunk_count) {
        if (lists_.size() < chunk_count) {
            lists_.resize(chunk_count);
        }
        for (std::size_t ordinal = 0; ordinal < chunk_count; ++ordinal) {
            lists_[ordinal].clear();
        }
        used_ = chunk_count;
    }

    std::size_t size() const noexcept { return used_; }

    std::vector<T>& operator[](std::size_t ordinal) noexcept {
        STRATA_ASSERT(ordinal < used_);
        return lists_[ordinal];
    }

    const std::vector<T>& operator[](std::size_t ordinal) const noexcept {
        STRATA_ASSERT(ordinal < used_);
        return lists_[ordinal];
    }

    std::size_t total_size() const noexcept {
        std::size_t total = 0;
        for (std::size_t ordinal = 0; ordinal < used_; ++ordinal) {
            total += lists_[ordinal].size();
        }
        return total;
    }

    void append_in_chunk_order(std::vector<T>& out) const {
        out.reserve(out.size() + total_size());
        for (std::size_t ordinal = 0; ordinal < used_; ++ordinal) {
            out.insert(out.end(), lists_[ordinal].begin(), lists_[ordinal].end());
        }
    }

    void reset_workers(std::size_t worker_count) {
        if (worker_lists_.size() < worker_count) {
            worker_lists_.resize(worker_count);
        }
        for (std::size_t worker_index = 0; worker_index < worker_count; ++worker_index) {
            worker_lists_[worker_index].items.clear();
        }
        workers_used_ = worker_count;
    }

    std::size_t worker_count() const noexcept { return workers_used_; }

    std::vector<T>& worker(std::size_t worker_index) noexcept {
        STRATA_ASSERT(worker_index < workers_used_);
        return worker_lists_[worker_index].items;
    }

    void append_in_worker_order(std::vector<T>& out) const {
        std::size_t total = 0;
        for (std::size_t worker_index = 0; worker_index < workers_used_; ++worker_index) {
            total += worker_lists_[worker_index].items.size();
        }
        out.reserve(out.size() + total);
        for (std::size_t worker_index = 0; worker_index < workers_used_; ++worker_index) {
            const std::vector<T>& items = worker_lists_[worker_index].items;
            out.insert(out.end(), items.begin(), items.end());
        }
    }

private:
    struct alignas(worker_slot_alignment) WorkerList {
        std::vector<T> items;
    };

    std::vector<std::vector<T>> lists_;
    std::size_t used_ = 0;
    std::vector<WorkerList> worker_lists_;
    std::size_t workers_used_ = 0;
};

}
