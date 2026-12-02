#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "strata/core/assertion.h"

namespace strata::core {

struct SlotHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    friend constexpr bool operator==(const SlotHandle&, const SlotHandle&) = default;
};

inline constexpr SlotHandle null_slot_handle{0xffffffffU, 0};

template <typename T>
class SlotMap {
public:
    SlotHandle insert(T value) {
        std::uint32_t slot_index = free_head_;
        if (slot_index == no_slot) {
            slot_index = static_cast<std::uint32_t>(slots_.size());
            slots_.push_back(Slot{});
        } else {
            free_head_ = slots_[slot_index].next_free;
        }
        Slot& slot = slots_[slot_index];
        slot.dense_index = static_cast<std::uint32_t>(values_.size());
        values_.push_back(std::move(value));
        dense_to_slot_.push_back(slot_index);
        return SlotHandle{slot_index, slot.generation};
    }

    bool contains(SlotHandle handle) const noexcept {
        return handle.index < slots_.size() && slots_[handle.index].generation == handle.generation &&
               slots_[handle.index].dense_index != no_slot;
    }

    T* get(SlotHandle handle) noexcept {
        return contains(handle) ? &values_[slots_[handle.index].dense_index] : nullptr;
    }

    const T* get(SlotHandle handle) const noexcept {
        return contains(handle) ? &values_[slots_[handle.index].dense_index] : nullptr;
    }

    bool erase(SlotHandle handle) {
        if (!contains(handle)) {
            return false;
        }
        Slot& slot = slots_[handle.index];
        const std::uint32_t dense_index = slot.dense_index;
        const std::uint32_t last = static_cast<std::uint32_t>(values_.size() - 1);
        if (dense_index != last) {
            values_[dense_index] = std::move(values_[last]);
            dense_to_slot_[dense_index] = dense_to_slot_[last];
            slots_[dense_to_slot_[dense_index]].dense_index = dense_index;
        }
        values_.pop_back();
        dense_to_slot_.pop_back();
        slot.dense_index = no_slot;
        ++slot.generation;
        slot.next_free = free_head_;
        free_head_ = handle.index;
        return true;
    }

    void clear() {
        for (std::size_t dense = values_.size(); dense > 0; --dense) {
            erase(handle_at(dense - 1));
        }
    }

    void reserve(std::size_t count) {
        slots_.reserve(count);
        values_.reserve(count);
        dense_to_slot_.reserve(count);
    }

    std::size_t size() const noexcept { return values_.size(); }
    bool empty() const noexcept { return values_.empty(); }

    std::span<T> values() noexcept { return values_; }
    std::span<const T> values() const noexcept { return values_; }

    SlotHandle handle_at(std::size_t dense_index) const noexcept {
        STRATA_ASSERT(dense_index < values_.size());
        const std::uint32_t slot_index = dense_to_slot_[dense_index];
        return SlotHandle{slot_index, slots_[slot_index].generation};
    }

private:
    static constexpr std::uint32_t no_slot = 0xffffffffU;

    struct Slot {
        std::uint32_t generation = 0;
        std::uint32_t dense_index = no_slot;
        std::uint32_t next_free = no_slot;
    };

    std::vector<Slot> slots_;
    std::vector<T> values_;
    std::vector<std::uint32_t> dense_to_slot_;
    std::uint32_t free_head_ = no_slot;
};

}
