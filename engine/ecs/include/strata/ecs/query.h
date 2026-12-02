#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "strata/core/merge_order.h"
#include "strata/ecs/archetype.h"
#include "strata/ecs/chunk_results.h"
#include "strata/ecs/chunk_view.h"
#include "strata/ecs/query_terms.h"
#include "strata/ecs/system_access.h"
#include "strata/ecs/system_context.h"
#include "strata/ecs/type_mask.h"
#include "strata/ecs/world.h"
#include "strata/jobs/index_range.h"
#include "strata/jobs/parallel_for.h"
#include "strata/jobs/task_context.h"

namespace strata::ecs {

inline constexpr std::size_t default_chunk_grain = 1;

struct QueryChunk {
    std::uint32_t match = 0;
    std::uint32_t archetype = 0;
    std::uint32_t chunk = 0;
};

template <typename... Terms>
class Query {
public:
    using View = ChunkView<Terms...>;

    explicit Query(const World& world)
        : term_ids_{world.components().require<typename Terms::component>()...} {
        static_assert(sizeof...(Terms) > 0, "a query needs at least one term");
        constexpr std::array<TermAccess, sizeof...(Terms)> accesses = {Terms::access...};
        for (std::size_t term = 0; term < term_ids_.size(); ++term) {
            if (accesses[term] == TermAccess::without) {
                excluded_.set(term_ids_[term]);
            } else {
                required_.set(term_ids_[term]);
            }
            if (accesses[term] == TermAccess::changed) {
                has_changed_filter_ = true;
            }
        }
    }

    void declare(SystemAccess& access) const noexcept {
        constexpr std::array<TermAccess, sizeof...(Terms)> accesses = {Terms::access...};
        for (std::size_t term = 0; term < term_ids_.size(); ++term) {
            if (accesses[term] == TermAccess::read || accesses[term] == TermAccess::changed) {
                access.component_reads.set(term_ids_[term]);
            } else if (accesses[term] == TermAccess::write) {
                access.component_writes.set(term_ids_[term]);
            }
        }
    }

    void prepare(SystemContext&) noexcept {}

    void refresh(const World& world) {
        if (archetype_epoch_ != world.archetype_epoch()) {
            matches_.clear();
            archetypes_seen_ = 0;
            archetype_epoch_ = world.archetype_epoch();
        }
        for (std::size_t index = archetypes_seen_; index < world.archetype_count(); ++index) {
            const Archetype& archetype = world.archetype(index);
            if (!archetype.mask().contains_all(required_) || archetype.mask().intersects(excluded_)) {
                continue;
            }
            Match match;
            match.archetype = archetype.index();
            constexpr std::array<bool, sizeof...(Terms)> has_column = {detail::term_has_column<Terms>...};
            for (std::size_t term = 0; term < term_ids_.size(); ++term) {
                match.columns[term] = has_column[term] ? archetype.column_of(term_ids_[term]) : no_column;
            }
            matches_.push_back(match);
        }
        archetypes_seen_ = world.archetype_count();
    }

    std::vector<std::uint32_t> matched_archetypes(const World& world) {
        refresh(world);
        std::vector<std::uint32_t> indices;
        indices.reserve(matches_.size());
        for (const Match& match : matches_) {
            indices.push_back(match.archetype);
        }
        return indices;
    }

    std::size_t count(const World& world) {
        refresh(world);
        std::size_t total = 0;
        for (const Match& match : matches_) {
            total += world.archetype(match.archetype).entity_count();
        }
        return total;
    }

    std::vector<QueryChunk> chunks(const World& world, std::uint64_t changed_since = 0) {
        gather_chunks(world, changed_since);
        return gathered_;
    }

    View view(World& world, const QueryChunk& chunk) const {
        return view(world, chunk, world.change_version(), ChunkVisit{});
    }

    View view(World& world, const QueryChunk& chunk, std::uint64_t write_version, ChunkVisit visit) const {
        constexpr std::array<TermAccess, sizeof...(Terms)> accesses = {Terms::access...};
        const Match& match = matches_[chunk.match];
        Archetype& archetype = world.archetype_for_iteration(match.archetype);
        std::array<std::byte*, sizeof...(Terms)> columns{};
        for (std::size_t term = 0; term < term_ids_.size(); ++term) {
            if (match.columns[term] == no_column) {
                continue;
            }
            if (accesses[term] == TermAccess::write) {
                columns[term] = archetype.column_data_for_write(chunk.chunk, match.columns[term], write_version);
            } else {
                columns[term] = const_cast<std::byte*>(archetype.column_data(chunk.chunk, match.columns[term]));
            }
        }
        return View(match.archetype, chunk.chunk, archetype.chunk_size(chunk.chunk),
                    archetype.entities(chunk.chunk).data(), columns, visit);
    }

    template <typename Function>
    void for_each_chunk(World& world, std::uint64_t changed_since, Function&& function) {
        gather_chunks(world, changed_since);
        const std::uint64_t version = world.change_version();
        for (std::uint32_t ordinal = 0; ordinal < gathered_.size(); ++ordinal) {
            View chunk_view = view(world, gathered_[ordinal], version, ChunkVisit{0, ordinal, 0});
            function(chunk_view);
        }
    }

    template <typename Function>
    void for_each_chunk(World& world, Function&& function) {
        for_each_chunk(world, 0, static_cast<Function&&>(function));
    }

    template <typename Function>
    void for_each_chunk(SystemContext& context, Function&& function) {
        gather_chunks(context.world(), context.last_run_version());
        const std::uint32_t loop = context.begin_loop();
        const std::uint32_t worker = context.worker_index();
        for (std::uint32_t ordinal = 0; ordinal < gathered_.size(); ++ordinal) {
            View chunk_view = view(context.world_for_declared_writes(), gathered_[ordinal], context.run_version(),
                                   ChunkVisit{loop, ordinal, worker});
            function(chunk_view);
        }
    }

    template <typename Function>
    void for_each_chunk_parallel(SystemContext& context, Function&& function,
                                 std::size_t grain = default_chunk_grain) {
        gather_chunks(context.world(), context.last_run_version());
        run_gathered_in_parallel(context, grain, function);
    }

    template <typename T, typename Map, typename Combine>
    T reduce_chunks(SystemContext& context, ChunkPartials<T>& partials, const T& identity, Map&& map,
                    Combine&& combine, std::size_t grain = default_chunk_grain) {
        return reduce_chunks_in<core::build_merge_order>(context, partials, identity, static_cast<Map&&>(map),
                                                         static_cast<Combine&&>(combine), grain);
    }

    template <typename T, typename Map, typename Combine>
    T reduce_chunks(SystemContext& context, const T& identity, Map&& map, Combine&& combine,
                    std::size_t grain = default_chunk_grain) {
        ChunkPartials<T> partials;
        return reduce_chunks(context, partials, identity, static_cast<Map&&>(map), static_cast<Combine&&>(combine),
                             grain);
    }

    template <core::MergeOrder order, typename T, typename Map, typename Combine>
    T reduce_chunks_in(SystemContext& context, ChunkPartials<T>& partials, const T& identity, Map&& map,
                       Combine&& combine, std::size_t grain = default_chunk_grain) {
        gather_chunks(context.world(), context.last_run_version());
        if constexpr (order == core::MergeOrder::canonical) {
            partials.reset(gathered_.size(), identity);
            run_gathered_in_parallel(context, grain, [&partials, &map](const View& chunk_view) {
                partials[chunk_view.chunk_ordinal()] = map(chunk_view);
            });
            return partials.fold_in_chunk_order(identity, combine);
        } else {
            partials.reset_workers(context.task_context().thread_count(), identity);
            run_gathered_in_parallel(context, grain, [&partials, &map, &combine](const View& chunk_view) {
                T chunk_result = map(chunk_view);
                T& accumulator = partials.worker(chunk_view.worker_index());
                accumulator = combine(std::move(accumulator), chunk_result);
            });
            return partials.fold_in_worker_order(identity, combine);
        }
    }

    template <typename T, typename Produce>
    void collect_chunks(SystemContext& context, ChunkOutputs<T>& outputs, std::vector<T>& out, Produce&& produce,
                        std::size_t grain = default_chunk_grain) {
        collect_chunks_in<core::build_merge_order>(context, outputs, out, static_cast<Produce&&>(produce), grain);
    }

    template <core::MergeOrder order, typename T, typename Produce>
    void collect_chunks_in(SystemContext& context, ChunkOutputs<T>& outputs, std::vector<T>& out,
                           Produce&& produce, std::size_t grain = default_chunk_grain) {
        gather_chunks(context.world(), context.last_run_version());
        if constexpr (order == core::MergeOrder::canonical) {
            outputs.reset(gathered_.size());
            run_gathered_in_parallel(context, grain, [&outputs, &produce](const View& chunk_view) {
                produce(chunk_view, outputs[chunk_view.chunk_ordinal()]);
            });
            outputs.append_in_chunk_order(out);
        } else {
            outputs.reset_workers(context.task_context().thread_count());
            run_gathered_in_parallel(context, grain, [&outputs, &produce](const View& chunk_view) {
                produce(chunk_view, outputs.worker(chunk_view.worker_index()));
            });
            outputs.append_in_worker_order(out);
        }
    }

    std::span<const QueryChunk> gathered_chunks() const noexcept { return gathered_; }

private:
    void gather_chunks(const World& world, std::uint64_t changed_since) {
        refresh(world);
        gathered_.clear();
        for (std::uint32_t match_index = 0; match_index < matches_.size(); ++match_index) {
            const Match& match = matches_[match_index];
            const Archetype& archetype = world.archetype(match.archetype);
            for (std::uint32_t chunk = 0; chunk < archetype.chunk_count(); ++chunk) {
                if (passes_change_filter(archetype, match, chunk, changed_since)) {
                    gathered_.push_back(QueryChunk{match_index, match.archetype, chunk});
                }
            }
        }
    }

    template <typename Function>
    void run_gathered_in_parallel(SystemContext& context, std::size_t grain, Function&& function) {
        const std::uint32_t loop = context.begin_loop();
        const std::uint64_t version = context.run_version();
        World& world = context.world_for_declared_writes();
        context.set_inside_parallel_loop(true);
        jobs::parallel_for(
            context.task_context(), jobs::IndexRange{0, gathered_.size()}, grain,
            [&](jobs::IndexRange leaf, jobs::TaskContext task) {
                for (std::size_t ordinal = leaf.begin; ordinal < leaf.end; ++ordinal) {
                    const ChunkVisit visit{loop, static_cast<std::uint32_t>(ordinal), task.worker_index()};
                    View chunk_view = view(world, gathered_[ordinal], version, visit);
                    function(chunk_view);
                }
            },
            context.job_label());
        context.set_inside_parallel_loop(false);
    }

    struct Match {
        std::uint32_t archetype = 0;
        std::array<std::uint32_t, sizeof...(Terms)> columns{};
    };

    bool passes_change_filter(const Archetype& archetype, const Match& match, std::uint32_t chunk,
                              std::uint64_t changed_since) const noexcept {
        if (archetype.chunk_size(chunk) == 0) {
            return false;
        }
        if (!has_changed_filter_) {
            return true;
        }
        constexpr std::array<TermAccess, sizeof...(Terms)> accesses = {Terms::access...};
        for (std::size_t term = 0; term < term_ids_.size(); ++term) {
            if (accesses[term] == TermAccess::changed &&
                archetype.column_version(chunk, match.columns[term]) <= changed_since) {
                return false;
            }
        }
        return true;
    }

    std::array<ComponentId, sizeof...(Terms)> term_ids_;
    TypeMask required_;
    TypeMask excluded_;
    bool has_changed_filter_ = false;
    std::vector<Match> matches_;
    std::vector<QueryChunk> gathered_;
    std::size_t archetypes_seen_ = 0;
    std::uint64_t archetype_epoch_ = 0;
};

}
