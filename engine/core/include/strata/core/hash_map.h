#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "strata/core/assertion.h"
#include "strata/core/default_hash.h"

namespace strata::core {

template <typename Key, typename Value, typename Hasher = DefaultHash<Key>>
class HashMap {
public:
    struct Entry {
        Key key;
        Value value;
    };

    struct InsertResult {
        Value* value;
        bool inserted;
    };

    HashMap() = default;

    InsertResult insert(const Key& key, Value value) {
        const std::uint64_t hash = hasher_(key);
        if (!table_.empty()) {
            const std::size_t position = find_position(key, hash);
            if (position != not_found) {
                return {&entries_[table_[position] - 1].value, false};
            }
        }
        grow_if_needed();
        entries_.push_back(Entry{key, std::move(value)});
        hashes_.push_back(hash);
        place(entries_.size() - 1, hash);
        return {&entries_.back().value, true};
    }

    Value& insert_or_assign(const Key& key, Value value) {
        if (Value* existing = find(key)) {
            *existing = std::move(value);
            return *existing;
        }
        return *insert(key, std::move(value)).value;
    }

    Value* find(const Key& key) noexcept {
        if (table_.empty()) {
            return nullptr;
        }
        const std::size_t position = find_position(key, hasher_(key));
        return position == not_found ? nullptr : &entries_[table_[position] - 1].value;
    }

    const Value* find(const Key& key) const noexcept {
        if (table_.empty()) {
            return nullptr;
        }
        const std::size_t position = find_position(key, hasher_(key));
        return position == not_found ? nullptr : &entries_[table_[position] - 1].value;
    }

    bool contains(const Key& key) const noexcept { return find(key) != nullptr; }

    bool erase(const Key& key) {
        if (table_.empty()) {
            return false;
        }
        const std::size_t position = find_position(key, hasher_(key));
        if (position == not_found) {
            return false;
        }
        const std::size_t entry_index = table_[position] - 1;
        remove_table_slot(position);
        const std::size_t last = entries_.size() - 1;
        if (entry_index != last) {
            const std::size_t last_position = locate_entry(last, hashes_[last]);
            table_[last_position] = static_cast<std::uint32_t>(entry_index + 1);
            entries_[entry_index] = std::move(entries_[last]);
            hashes_[entry_index] = hashes_[last];
        }
        entries_.pop_back();
        hashes_.pop_back();
        return true;
    }

    void clear() {
        entries_.clear();
        hashes_.clear();
        table_.assign(table_.size(), 0);
    }

    void reserve(std::size_t count) {
        std::size_t wanted = minimum_table_size;
        while (count * max_load_denominator > wanted * max_load_numerator) {
            wanted *= 2;
        }
        if (wanted > table_.size()) {
            rebuild(wanted);
        }
        entries_.reserve(count);
        hashes_.reserve(count);
    }

    std::size_t size() const noexcept { return entries_.size(); }
    bool empty() const noexcept { return entries_.empty(); }
    std::size_t table_size() const noexcept { return table_.size(); }

    std::span<Entry> entries() noexcept { return entries_; }
    std::span<const Entry> entries() const noexcept { return entries_; }

    auto begin() noexcept { return entries_.begin(); }
    auto end() noexcept { return entries_.end(); }
    auto begin() const noexcept { return entries_.begin(); }
    auto end() const noexcept { return entries_.end(); }

private:
    static constexpr std::size_t not_found = static_cast<std::size_t>(-1);
    static constexpr std::size_t minimum_table_size = 8;
    static constexpr std::size_t max_load_numerator = 3;
    static constexpr std::size_t max_load_denominator = 4;

    std::size_t mask() const noexcept { return table_.size() - 1; }

    std::size_t find_position(const Key& key, std::uint64_t hash) const noexcept {
        std::size_t position = static_cast<std::size_t>(hash) & mask();
        while (table_[position] != 0) {
            const std::size_t entry_index = table_[position] - 1;
            if (hashes_[entry_index] == hash && entries_[entry_index].key == key) {
                return position;
            }
            position = (position + 1) & mask();
        }
        return not_found;
    }

    std::size_t locate_entry(std::size_t entry_index, std::uint64_t hash) const noexcept {
        std::size_t position = static_cast<std::size_t>(hash) & mask();
        while (table_[position] != entry_index + 1) {
            position = (position + 1) & mask();
        }
        return position;
    }

    void place(std::size_t entry_index, std::uint64_t hash) noexcept {
        std::size_t position = static_cast<std::size_t>(hash) & mask();
        while (table_[position] != 0) {
            position = (position + 1) & mask();
        }
        table_[position] = static_cast<std::uint32_t>(entry_index + 1);
    }

    void remove_table_slot(std::size_t hole) noexcept {
        std::size_t scan = hole;
        for (;;) {
            scan = (scan + 1) & mask();
            if (table_[scan] == 0) {
                break;
            }
            const std::size_t home = static_cast<std::size_t>(hashes_[table_[scan] - 1]) & mask();
            const bool home_between = hole <= scan ? (hole < home && home <= scan)
                                                   : (hole < home || home <= scan);
            if (home_between) {
                continue;
            }
            table_[hole] = table_[scan];
            hole = scan;
        }
        table_[hole] = 0;
    }

    void grow_if_needed() {
        if (table_.empty()) {
            rebuild(minimum_table_size);
            return;
        }
        if ((entries_.size() + 1) * max_load_denominator > table_.size() * max_load_numerator) {
            rebuild(table_.size() * 2);
        }
    }

    void rebuild(std::size_t new_table_size) {
        table_.assign(new_table_size, 0);
        for (std::size_t index = 0; index < entries_.size(); ++index) {
            place(index, hashes_[index]);
        }
    }

    std::vector<Entry> entries_;
    std::vector<std::uint64_t> hashes_;
    std::vector<std::uint32_t> table_;
    Hasher hasher_{};
};

}
