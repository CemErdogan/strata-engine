#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "strata/core/merge_order.h"
#include "strata/core/radix_sort.h"
#include "strata/core/vec2.h"
#include "strata/jobs/job_label.h"
#include "strata/jobs/task_context.h"
#include "strata/sim/physics_components.h"
#include "strata/sim/physics_kernels.h"
#include "strata/sim/spatial_grid.h"

namespace strata::sim::physics {

inline constexpr std::uint32_t contact_cells_per_leaf = 256;

SpatialGridConfig grid_config_for(const Settings& settings);

class PhysicsFrame {
public:
    explicit PhysicsFrame(const Settings& settings);

    PhysicsFrame(const PhysicsFrame&) = delete;
    PhysicsFrame& operator=(const PhysicsFrame&) = delete;

    void resize(std::size_t body_count);
    void set_body(std::uint32_t slot, const SolverBody& body, const ContactCache& cache) noexcept;
    void set_static_body(std::uint32_t slot, const SolverBody& body) noexcept;
    void finish_bodies();

    void build_grid();
    void build_grid_parallel(jobs::TaskContext task, jobs::JobLabel label = {});

    void find_contacts(core::ContactOrder contact_order = core::build_contact_order);
    void find_contacts_parallel(jobs::TaskContext task, core::MergeOrder order,
                                core::ContactOrder contact_order = core::build_contact_order, jobs::JobLabel label = {});
    void order_contacts(core::MergeOrder order, core::ContactOrder contact_order = core::build_contact_order);

    void solve(const Settings& settings);

    std::size_t body_count() const noexcept { return bodies_.size(); }
    const SolverBody& body(std::uint32_t slot) const noexcept { return bodies_[slot]; }
    std::span<const SolverBody> bodies() const noexcept { return bodies_; }
    const ContactCache& solved_cache(std::uint32_t slot) const noexcept { return caches_[slot]; }
    std::span<const Contact> contacts() const noexcept { return contacts_; }
    std::span<const std::uint32_t> large_bodies() const noexcept { return large_bodies_; }
    const SpatialGrid& grid() const noexcept { return grid_; }
    const Settings& settings() const noexcept { return settings_; }

    void collect_cell_contacts(std::uint32_t first_cell, std::uint32_t end_cell, std::vector<Contact>& out) const;
    void order_cell_items(std::uint32_t first_cell, std::uint32_t end_cell);
    std::span<const std::uint32_t> items_of_cell(std::uint32_t cell) const noexcept;

private:
    struct alignas(64) WorkerContacts {
        std::vector<Contact> items;
    };

    void test_pair(std::uint32_t first, std::uint32_t second, std::vector<Contact>& out) const;
    void test_large_bodies(std::uint32_t item, std::vector<Contact>& out) const;
    void store_warm_starts();
    void sort_contacts_by_logical_pair();
    void prepare_cell_items(core::ContactOrder contact_order);

    Settings settings_;
    std::vector<SolverBody> bodies_;
    std::vector<core::Vec2> positions_;
    std::vector<ContactCache> caches_;
    std::vector<std::uint8_t> large_flags_;
    std::vector<std::uint32_t> large_bodies_;
    SpatialGrid grid_;
    std::vector<Contact> contacts_;
    std::vector<std::uint32_t> ordered_items_;
    bool cell_items_ordered_ = false;
    std::vector<Contact> sorted_contacts_;
    std::vector<core::KeyedIndex> contact_keys_;
    std::vector<core::KeyedIndex> key_scratch_;
    std::vector<std::vector<Contact>> leaf_contacts_;
    std::vector<WorkerContacts> worker_contacts_;
};

}
