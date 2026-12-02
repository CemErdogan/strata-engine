#include "block_script.h"

#include <algorithm>
#include <array>
#include <cstdint>

#include "block_placement.h"

namespace strata::samples::block {
namespace {

constexpr std::uint32_t road_gunners = 2;
constexpr std::uint32_t plaza_inset = 1;
constexpr std::uint32_t inner_barricade_percent = 45;
constexpr std::uint32_t inner_barricade_step = 10;
constexpr std::uint32_t inner_barricade_limit = 8;
constexpr std::uint32_t wall_search_cells = 12;
constexpr std::uint32_t gunner_post_stride = 2;
constexpr std::uint32_t rocketeer_post_offset = 5;
constexpr std::uint32_t rocketeer_post_stride = 6;

struct Site {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
};

class PlanBuilder {
public:
    PlanBuilder(const CityMap& city, const FlowField& field, const BlockParameters& block_parameters)
        : city_(city), field_(field), parameters_(block_parameters), taken_(city.cells.size(), 0) {}

    std::vector<ScriptedCommand> build() {
        plan_walls();
        plan_units();
        const std::uint64_t last_tick = pace_orders();
        const std::uint64_t start_tick = last_tick + script_order_interval + script_start_delay;
        plan_.push_back(ScriptedCommand{start_tick, PlayerCommand{CommandKind::start_defence, 0, 0, 0, 0, 0}});
        plan_moves(start_tick);
        std::sort(plan_.begin(), plan_.end(),
                  [](const ScriptedCommand& left, const ScriptedCommand& right) { return left.tick < right.tick; });
        return std::move(plan_);
    }

private:
    std::vector<std::uint32_t> path_behind(const CellRect& entrance) const {
        std::vector<std::uint32_t> path;
        auto cell = static_cast<std::uint32_t>(
            city_.index_of(entrance.x + entrance.width, entrance.y + entrance.height / 2));
        while (path.size() < field_.cells().size()) {
            const std::uint8_t value = field_.cells()[cell];
            const std::uint32_t direction = value & flow_direction_mask;
            if ((value & cell_core) != 0 || direction == 0) {
                break;
            }
            path.push_back(cell);
            const auto x = static_cast<std::int64_t>(cell % city_.columns) + flow_step_x[direction];
            const auto y = static_cast<std::int64_t>(cell / city_.columns) + flow_step_y[direction];
            cell = static_cast<std::uint32_t>(y * city_.columns + x);
        }
        return path;
    }

    void push(CommandKind kind, Site site) {
        plan_.push_back(ScriptedCommand{0, PlayerCommand{kind, site.x, site.y, 0, 0, 0}});
    }

    std::uint64_t pace_orders() {
        const std::uint64_t orders = plan_.size();
        const std::uint64_t interval =
            orders <= script_paced_orders
                ? script_order_interval
                : std::max<std::uint64_t>(script_order_interval * script_paced_orders / orders, 1);
        std::uint64_t tick = script_first_tick;
        for (ScriptedCommand& order : plan_) {
            order.tick = tick;
            tick += interval;
        }
        return orders == 0 ? script_first_tick : tick - interval;
    }

    std::uint32_t inner_barricades() const noexcept {
        const std::uint32_t scale = scaled_budget(1, parameters_.stress_walkers);
        return std::min(scale, inner_barricade_limit);
    }

    static std::uint32_t inner_barricade_percent_of(std::uint32_t line) noexcept {
        const std::uint32_t offset = (line + 1) / 2 * inner_barricade_step;
        return line % 2 == 1 ? inner_barricade_percent + offset : inner_barricade_percent - offset;
    }

    bool take_wall_kind(std::uint32_t cells, std::uint32_t preferred, std::uint32_t& kind) {
        for (const std::uint32_t candidate : {preferred, 1U - preferred}) {
            if (walls_planned_[candidate] + cells <= parameters_.wall_budget[candidate]) {
                walls_planned_[candidate] += cells;
                kind = candidate;
                return true;
            }
        }
        return false;
    }

    bool wall_over(const CellRect& cells, std::uint32_t preferred_kind) {
        std::uint32_t kind = 0;
        if (!take_wall_kind(cells.width * cells.height, preferred_kind, kind)) {
            return false;
        }
        for (std::uint32_t y = cells.y; y < cells.y + cells.height; ++y) {
            for (std::uint32_t x = cells.x; x < cells.x + cells.width; ++x) {
                const std::size_t cell = city_.index_of(x, y);
                taken_[cell] = 1;
                field_.flags()[cell] |= cell_wall;
                push(kind == brick_wall_kind ? CommandKind::place_brick_wall : CommandKind::place_wood_wall,
                     Site{x, y});
            }
        }
        return true;
    }

    void wall_street_behind(const CellRect& entrance, std::uint32_t line) {
        const std::vector<std::uint32_t> path = path_behind(entrance);
        const std::size_t first = path.size() * inner_barricade_percent_of(line) / 100;
        for (std::size_t index = first; index < first + wall_search_cells && index < path.size(); ++index) {
            const CellGrid grid{field_.flags(), city_.columns, city_.rows};
            const WallSpan span =
                choose_wall_span(grid, city_, path[index] % city_.columns, path[index] / city_.columns);
            if (span.valid && !span.occupied) {
                wall_over(span.cells, wood_wall_kind);
                return;
            }
        }
    }

    void plan_walls() {
        for (const CellRect& entrance : city_.entrances) {
            for (std::uint32_t column = 0; column < entrance.width; ++column) {
                wall_over(CellRect{entrance.x + column, entrance.y, 1, entrance.height}, brick_wall_kind);
            }
        }
        for (std::uint32_t line = 0; line < inner_barricades(); ++line) {
            for (const CellRect& entrance : city_.entrances) {
                wall_street_behind(entrance, line);
            }
        }
    }

    bool claim(std::int64_t x, std::int64_t y, CellKind first, CellKind second, Site& out) {
        if (!city_.contains(x, y)) {
            return false;
        }
        const std::size_t cell = city_.index_of(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
        const CellKind kind = static_cast<CellKind>(city_.cells[cell]);
        if (taken_[cell] != 0 || (kind != first && kind != second)) {
            return false;
        }
        taken_[cell] = 1;
        out = Site{static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)};
        return true;
    }

    bool claim_post(const CellRect& entrance, std::uint32_t column, std::uint32_t distance, bool north, Site& out) {
        const std::int64_t x = entrance.x + column;
        const std::int64_t y = north ? static_cast<std::int64_t>(entrance.y) - 1 - distance
                                     : static_cast<std::int64_t>(entrance.y) + entrance.height + distance;
        return claim(x, y, CellKind::building, CellKind::building, out);
    }

    void post_gunners(std::uint32_t& gunners, std::uint32_t first_distance) {
        const std::uint32_t rounds = city_.rows / gunner_post_stride;
        for (std::uint32_t round = 0; round < rounds && gunners > 0; ++round) {
            for (const CellRect& entrance : city_.entrances) {
                for (const bool north : {true, false}) {
                    Site site;
                    if (gunners > 0 &&
                        claim_post(entrance, 0, first_distance + round * gunner_post_stride, north, site)) {
                        push(CommandKind::place_gunner, site);
                        posts_.push_back(site);
                        --gunners;
                    }
                }
            }
        }
    }

    void post_rocketeers(std::uint32_t rocketeers) {
        const std::uint32_t rounds = city_.rows / rocketeer_post_stride;
        for (std::uint32_t round = 0; round < rounds && rocketeers > 0; ++round) {
            for (const CellRect& entrance : city_.entrances) {
                for (const bool north : {true, false}) {
                    Site site;
                    if (rocketeers > 0 &&
                        claim_post(entrance, entrance.width - 1,
                                   rocketeer_post_offset + round * rocketeer_post_stride, north, site)) {
                        push(CommandKind::place_rocketeer, site);
                        --rocketeers;
                    }
                }
            }
        }
    }

    void plan_units() {
        std::uint32_t gunners = parameters_.unit_budget[gunner_kind];
        const std::int64_t left = city_.plaza.x + plaza_inset;
        const std::int64_t top = city_.plaza.y + plaza_inset;
        const std::int64_t right = city_.plaza.x + city_.plaza.width - 1 - plaza_inset;
        const std::int64_t bottom = city_.plaza.y + city_.plaza.height - 1 - plaza_inset;
        const Site corners[4] = {Site{static_cast<std::uint32_t>(left), static_cast<std::uint32_t>(top)},
                                 Site{static_cast<std::uint32_t>(left), static_cast<std::uint32_t>(bottom)},
                                 Site{static_cast<std::uint32_t>(right), static_cast<std::uint32_t>(top)},
                                 Site{static_cast<std::uint32_t>(right), static_cast<std::uint32_t>(bottom)}};
        std::uint32_t on_the_road = 0;
        if (gunners > road_gunners) {
            gunners -= road_gunners;
            on_the_road = road_gunners;
        }
        post_gunners(gunners, 0);
        post_rocketeers(parameters_.unit_budget[rocketeer_kind]);
        for (std::uint32_t index = 0; index < on_the_road; ++index) {
            Site site;
            if (claim(corners[index].x, corners[index].y, CellKind::plaza, CellKind::road, site)) {
                push(CommandKind::place_gunner, site);
                road_sites_.push_back(site);
            }
        }
        spare_road_sites_ = {corners[2], corners[3]};
    }

    void plan_moves(std::uint64_t start_tick) {
        for (std::size_t index = 0; index < road_sites_.size() && index < spare_road_sites_.size(); ++index) {
            const Site from = road_sites_[index];
            const Site to = spare_road_sites_[index];
            const std::size_t cell = city_.index_of(to.x, to.y);
            if (taken_[cell] != 0) {
                continue;
            }
            taken_[cell] = 1;
            plan_.push_back(ScriptedCommand{start_tick + script_road_move_offset + index * script_move_interval,
                                            PlayerCommand{CommandKind::move_unit, to.x, to.y, from.x, from.y, 0}});
        }
        for (std::uint32_t move = 0; move < script_move_count && !posts_.empty() && !city_.entrances.empty(); ++move) {
            const std::size_t unit = posts_.size() - 1 - move % posts_.size();
            const CellRect& entrance = city_.entrances[move % city_.entrances.size()];
            Site to;
            if (!claim_post(entrance, 0, 1 + (move / 2) * gunner_post_stride, move % 2 == 0, to)) {
                continue;
            }
            const Site from = posts_[unit];
            posts_[unit] = to;
            plan_.push_back(ScriptedCommand{start_tick + (move + 1) * script_move_interval,
                                            PlayerCommand{CommandKind::move_unit, to.x, to.y, from.x, from.y, 0}});
        }
    }

    const CityMap& city_;
    FlowField field_;
    const BlockParameters& parameters_;
    std::vector<std::uint8_t> taken_;
    std::array<std::uint32_t, wall_kind_count> walls_planned_{};
    std::vector<ScriptedCommand> plan_;
    std::vector<Site> road_sites_;
    std::vector<Site> spare_road_sites_;
    std::vector<Site> posts_;
};

}

std::vector<ScriptedCommand> make_scripted_plan(const CityMap& city, const FlowField& field,
                                                const BlockParameters& block_parameters) {
    return PlanBuilder(city, field, block_parameters).build();
}

}
