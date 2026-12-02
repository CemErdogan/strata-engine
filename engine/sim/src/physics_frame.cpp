#include "strata/sim/physics_frame.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <utility>

#include "strata/core/assertion.h"
#include "strata/jobs/index_range.h"
#include "strata/jobs/parallel_for.h"

namespace strata::sim::physics {

SpatialGridConfig grid_config_for(const Settings& settings) {
    return fit_grid_config(core::Vec2{0.0F, 0.0F}, core::Vec2{settings.world_width, settings.world_height},
                           grid_cell_size(settings));
}

PhysicsFrame::PhysicsFrame(const Settings& settings) : settings_(settings), grid_(grid_config_for(settings)) {}

void PhysicsFrame::resize(std::size_t body_count) {
    bodies_.resize(body_count);
    positions_.resize(body_count);
    caches_.resize(body_count);
    large_flags_.resize(body_count);
}

void PhysicsFrame::set_body(std::uint32_t slot, const SolverBody& body, const ContactCache& cache) noexcept {
    bodies_[slot] = body;
    positions_[slot] = body.position;
    caches_[slot] = cache;
}

void PhysicsFrame::set_static_body(std::uint32_t slot, const SolverBody& body) noexcept {
    bodies_[slot] = body;
    positions_[slot] = body.position;
    caches_[slot] = ContactCache{};
}

void PhysicsFrame::finish_bodies() {
    large_bodies_.clear();
    for (std::uint32_t slot = 0; slot < bodies_.size(); ++slot) {
        const bool large = !fits_grid(bodies_[slot], settings_);
        STRATA_ASSERT_MSG(!large || !is_dynamic(bodies_[slot]), "bodies larger than a grid cell must be static");
        large_flags_[slot] = large ? 1U : 0U;
        if (large) {
            large_bodies_.push_back(slot);
        }
    }
    std::sort(large_bodies_.begin(), large_bodies_.end(), [this](std::uint32_t left, std::uint32_t right) {
        return bodies_[left].logical_id < bodies_[right].logical_id;
    });
}

void PhysicsFrame::build_grid() {
    grid_.build(positions_, grid_range_count_for(positions_.size()));
}

void PhysicsFrame::build_grid_parallel(jobs::TaskContext task, jobs::JobLabel label) {
    grid_.build_parallel(positions_, grid_range_count_for(positions_.size()), task, label);
}

void PhysicsFrame::test_pair(std::uint32_t first, std::uint32_t second, std::vector<Contact>& out) const {
    if (const std::optional<Contact> contact = collide(bodies_, first, second, settings_.contact_margin)) {
        out.push_back(*contact);
    }
}

void PhysicsFrame::test_large_bodies(std::uint32_t item, std::vector<Contact>& out) const {
    for (const std::uint32_t large : large_bodies_) {
        test_pair(item, large, out);
    }
}

std::span<const std::uint32_t> PhysicsFrame::items_of_cell(std::uint32_t cell) const noexcept {
    const std::span<const std::uint32_t> items = grid_.cell_items(cell);
    if (!cell_items_ordered_) {
        return items;
    }
    const auto offset = static_cast<std::size_t>(items.data() - grid_.sorted_items().data());
    return {ordered_items_.data() + offset, items.size()};
}

void PhysicsFrame::order_cell_items(std::uint32_t first_cell, std::uint32_t end_cell) {
    for (std::uint32_t cell = first_cell; cell < end_cell; ++cell) {
        const std::span<const std::uint32_t> items = grid_.cell_items(cell);
        if (items.empty()) {
            continue;
        }
        const auto offset = static_cast<std::size_t>(items.data() - grid_.sorted_items().data());
        std::uint32_t* const ordered = ordered_items_.data() + offset;
        for (std::size_t index = 0; index < items.size(); ++index) {
            const std::uint32_t item = items[index];
            const std::uint32_t logical_id = bodies_[item].logical_id;
            std::size_t position = index;
            while (position > 0 && bodies_[ordered[position - 1]].logical_id > logical_id) {
                ordered[position] = ordered[position - 1];
                --position;
            }
            ordered[position] = item;
        }
    }
}

void PhysicsFrame::prepare_cell_items(core::ContactOrder contact_order) {
    cell_items_ordered_ = contact_order == core::ContactOrder::cell;
    if (cell_items_ordered_) {
        ordered_items_.resize(grid_.sorted_items().size());
    }
}

void PhysicsFrame::collect_cell_contacts(std::uint32_t first_cell, std::uint32_t end_cell,
                                         std::vector<Contact>& out) const {
    const SpatialGridConfig& config = grid_.config();
    for (std::uint32_t cell = first_cell; cell < end_cell; ++cell) {
        const std::span<const std::uint32_t> items = items_of_cell(cell);
        if (items.empty()) {
            continue;
        }
        const std::uint32_t column = cell % config.columns;
        const std::uint32_t row = cell / config.columns;
        std::uint32_t neighbours[4];
        std::uint32_t neighbour_count = 0;
        if (column + 1 < config.columns) {
            neighbours[neighbour_count++] = cell + 1;
        }
        if (row + 1 < config.rows) {
            if (column > 0) {
                neighbours[neighbour_count++] = cell + config.columns - 1;
            }
            neighbours[neighbour_count++] = cell + config.columns;
            if (column + 1 < config.columns) {
                neighbours[neighbour_count++] = cell + config.columns + 1;
            }
        }
        for (std::size_t index = 0; index < items.size(); ++index) {
            const std::uint32_t item = items[index];
            if (large_flags_[item] != 0U) {
                continue;
            }
            for (std::size_t other = index + 1; other < items.size(); ++other) {
                if (large_flags_[items[other]] == 0U) {
                    test_pair(item, items[other], out);
                }
            }
            for (std::uint32_t neighbour = 0; neighbour < neighbour_count; ++neighbour) {
                for (const std::uint32_t other : items_of_cell(neighbours[neighbour])) {
                    if (large_flags_[other] == 0U) {
                        test_pair(item, other, out);
                    }
                }
            }
            if (is_dynamic(bodies_[item])) {
                test_large_bodies(item, out);
            }
        }
    }
}

void PhysicsFrame::find_contacts(core::ContactOrder contact_order) {
    contacts_.clear();
    prepare_cell_items(contact_order);
    if (cell_items_ordered_) {
        order_cell_items(0, grid_.cell_count());
    }
    collect_cell_contacts(0, grid_.cell_count(), contacts_);
}

void PhysicsFrame::find_contacts_parallel(jobs::TaskContext task, core::MergeOrder order,
                                          core::ContactOrder contact_order, jobs::JobLabel label) {
    contacts_.clear();
    const jobs::IndexRange cells{0, grid_.cell_count()};
    prepare_cell_items(order == core::MergeOrder::canonical ? contact_order : core::ContactOrder::pair);
    if (cell_items_ordered_) {
        jobs::parallel_for(
            task, cells, grid_cells_per_leaf,
            [this](jobs::IndexRange leaf, std::uint32_t) {
                order_cell_items(static_cast<std::uint32_t>(leaf.begin), static_cast<std::uint32_t>(leaf.end));
            },
            label);
    }
    if (order == core::MergeOrder::canonical) {
        const std::size_t leaves = jobs::leaf_count(cells, contact_cells_per_leaf);
        if (leaf_contacts_.size() < leaves) {
            leaf_contacts_.resize(leaves);
        }
        jobs::parallel_for(
            task, cells, contact_cells_per_leaf,
            [this, cells](jobs::IndexRange leaf, std::uint32_t) {
                std::vector<Contact>& out = leaf_contacts_[jobs::leaf_index(cells, contact_cells_per_leaf, leaf)];
                out.clear();
                collect_cell_contacts(static_cast<std::uint32_t>(leaf.begin), static_cast<std::uint32_t>(leaf.end),
                                      out);
            },
            label);
        std::size_t total = 0;
        for (std::size_t leaf = 0; leaf < leaves; ++leaf) {
            total += leaf_contacts_[leaf].size();
        }
        contacts_.reserve(total);
        for (std::size_t leaf = 0; leaf < leaves; ++leaf) {
            contacts_.insert(contacts_.end(), leaf_contacts_[leaf].begin(), leaf_contacts_[leaf].end());
        }
        return;
    }
    const std::size_t workers = task.thread_count();
    if (worker_contacts_.size() < workers) {
        worker_contacts_.resize(workers);
    }
    for (std::size_t worker = 0; worker < workers; ++worker) {
        worker_contacts_[worker].items.clear();
    }
    jobs::parallel_for(
        task, cells, contact_cells_per_leaf,
        [this](jobs::IndexRange leaf, std::uint32_t worker) {
            collect_cell_contacts(static_cast<std::uint32_t>(leaf.begin), static_cast<std::uint32_t>(leaf.end),
                                  worker_contacts_[worker].items);
        },
        label);
    for (std::size_t worker = 0; worker < workers; ++worker) {
        contacts_.insert(contacts_.end(), worker_contacts_[worker].items.begin(), worker_contacts_[worker].items.end());
    }
}

void PhysicsFrame::sort_contacts_by_logical_pair() {
    std::uint32_t largest_partner = 0;
    for (const Contact& contact : contacts_) {
        largest_partner = std::max(largest_partner, contact.logical_b);
    }
    const auto partner_bits = static_cast<std::uint32_t>(std::bit_width(largest_partner));
    contact_keys_.resize(contacts_.size());
    for (std::uint32_t index = 0; index < contacts_.size(); ++index) {
        const Contact& contact = contacts_[index];
        contact_keys_[index] =
            core::KeyedIndex{(static_cast<std::uint64_t>(contact.logical_a) << partner_bits) | contact.logical_b, index, 0};
    }
    core::radix_sort_into_canonical_order<core::MergeOrder::canonical>(contact_keys_, key_scratch_);
    sorted_contacts_.resize(contacts_.size());
    for (std::size_t position = 0; position < contact_keys_.size(); ++position) {
        sorted_contacts_[position] = contacts_[contact_keys_[position].index];
    }
    std::swap(contacts_, sorted_contacts_);
}

void PhysicsFrame::order_contacts(core::MergeOrder order, core::ContactOrder contact_order) {
    if (order == core::MergeOrder::canonical && contact_order == core::ContactOrder::pair) {
        sort_contacts_by_logical_pair();
    }
}

void PhysicsFrame::store_warm_starts() {
    for (std::uint32_t slot = 0; slot < bodies_.size(); ++slot) {
        caches_[slot] = ContactCache{};
    }
    for (const Contact& contact : contacts_) {
        ContactCache& cache = caches_[contact.body_a];
        if (cache.count < warm_start_slots) {
            cache.slots[cache.count] = WarmStart{contact.logical_b, contact.normal_impulse, contact.tangent_impulse};
            ++cache.count;
        }
    }
}

void PhysicsFrame::solve(const Settings& settings) {
    const std::span<SolverBody> bodies(bodies_);
    for (Contact& contact : contacts_) {
        prepare_contact(contact, bodies, caches_[contact.body_a], settings);
    }
    for (const Contact& contact : contacts_) {
        warm_start_contact(contact, bodies);
    }
    for (std::uint32_t iteration = 0; iteration < settings.velocity_iterations; ++iteration) {
        for (Contact& contact : contacts_) {
            solve_contact(contact, bodies);
        }
    }
    store_warm_starts();

    for (SolverBody& body : bodies_) {
        if (is_dynamic(body)) {
            integrate_body(body);
        }
    }
    for (std::uint32_t iteration = 0; iteration < settings.position_iterations; ++iteration) {
        for (const Contact& contact : contacts_) {
            correct_position(contact, bodies, positions_, settings);
        }
    }
}

}
