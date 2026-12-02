#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <vector>

#include "strata/core/pcg32.h"
#include "strata/ecs/query.h"
#include "strata/ecs/world.h"

using namespace strata::ecs;

namespace {

struct Alpha {
    std::uint32_t value = 0;
};

struct Beta {
    float x = 0.0F;
    float y = 0.0F;
};

struct Gamma {
    std::uint64_t value = 0;
    std::uint16_t extra[4] = {};
};

struct Marker {};

struct ModelEntity {
    Entity handle;
    std::optional<Alpha> alpha;
    std::optional<Beta> beta;
    std::optional<Gamma> gamma;
    bool marker = false;
};

class ReferenceModel {
public:
    Entity predict_create() const {
        if (!free_.empty()) {
            const std::uint32_t index = free_.back();
            return Entity{index, generations_[index]};
        }
        return Entity{static_cast<std::uint32_t>(generations_.size()), 0};
    }

    ModelEntity& create(Entity handle) {
        if (!free_.empty()) {
            free_.pop_back();
        } else {
            generations_.push_back(0);
        }
        return live_[handle.index] = ModelEntity{handle, {}, {}, {}, false};
    }

    void destroy(Entity handle) {
        live_.erase(handle.index);
        ++generations_[handle.index];
        free_.push_back(handle.index);
    }

    std::map<std::uint32_t, ModelEntity>& live() { return live_; }

private:
    std::map<std::uint32_t, ModelEntity> live_;
    std::vector<std::uint32_t> generations_;
    std::vector<std::uint32_t> free_;
};

template <typename T>
bool same_bytes(const T* stored, const std::optional<T>& expected) {
    if (!expected) {
        return stored == nullptr;
    }
    return stored != nullptr && std::memcmp(stored, &*expected, sizeof(T)) == 0;
}

Alpha random_alpha(strata::core::Pcg32& random) { return Alpha{random.next_u32()}; }

Beta random_beta(strata::core::Pcg32& random) {
    return Beta{random.next_float_range(-100.0F, 100.0F), random.next_float_range(-100.0F, 100.0F)};
}

Gamma random_gamma(strata::core::Pcg32& random) {
    Gamma gamma;
    gamma.value = random.next_u64();
    for (std::uint16_t& extra : gamma.extra) {
        extra = static_cast<std::uint16_t>(random.next_u32());
    }
    return gamma;
}

void compare(World& world, ReferenceModel& model) {
    REQUIRE(world.entity_count() == model.live().size());
    std::size_t alpha_count = 0;
    std::size_t beta_without_marker = 0;
    std::uint64_t alpha_sum = 0;
    for (const auto& [index, expected] : model.live()) {
        REQUIRE(world.alive(expected.handle));
        REQUIRE(same_bytes(world.get<Alpha>(expected.handle), expected.alpha));
        REQUIRE(same_bytes(world.get<Beta>(expected.handle), expected.beta));
        REQUIRE(same_bytes(world.get<Gamma>(expected.handle), expected.gamma));
        REQUIRE(world.has<Marker>(expected.handle) == expected.marker);
        if (expected.alpha) {
            ++alpha_count;
            alpha_sum += expected.alpha->value;
        }
        if (expected.beta && !expected.marker) {
            ++beta_without_marker;
        }
    }
    Query<Read<Alpha>> alphas(world);
    Query<Read<Beta>, Without<Marker>> unmarked_betas(world);
    CHECK(alphas.count(world) == alpha_count);
    CHECK(unmarked_betas.count(world) == beta_without_marker);
    std::uint64_t iterated_sum = 0;
    std::size_t iterated_rows = 0;
    alphas.for_each_chunk(world, [&](const auto& view) {
        const auto values = view.template read<Alpha>();
        for (std::uint32_t row = 0; row < view.size(); ++row) {
            iterated_sum += values[row].value;
            const Entity entity = view.entity(row);
            REQUIRE(model.live().contains(entity.index));
            REQUIRE(model.live().at(entity.index).handle == entity);
            ++iterated_rows;
        }
    });
    CHECK(iterated_sum == alpha_sum);
    CHECK(iterated_rows == alpha_count);
}

}

TEST_CASE("100000 random operations agree with a reference model") {
    constexpr int operation_count = 100000;
    constexpr int compare_interval = 2000;
    constexpr std::size_t live_cap = 2500;
    World world;
    world.register_component<Alpha>();
    world.register_component<Beta>();
    world.register_component<Gamma>();
    world.register_component<Marker>();
    ReferenceModel model;
    strata::core::Pcg32 random(20261128, 7);
    std::vector<Entity> stale;

    const auto pick_live = [&]() -> ModelEntity& {
        auto iterator = model.live().begin();
        std::advance(iterator, static_cast<long>(random.bounded(static_cast<std::uint32_t>(model.live().size()))));
        return iterator->second;
    };

    for (int operation = 0; operation < operation_count; ++operation) {
        std::uint32_t choice = random.bounded(100);
        if (model.live().empty()) {
            choice = 0;
        } else if (model.live().size() >= live_cap && choice < 30) {
            choice = 30;
        }
        if (choice < 25) {
            const Entity predicted = model.predict_create();
            ModelEntity& expected = model.create(predicted);
            std::vector<ComponentValue> values;
            Alpha alpha{};
            Beta beta{};
            Gamma gamma{};
            Marker marker{};
            if (random.next_bool()) {
                alpha = random_alpha(random);
                expected.alpha = alpha;
                values.push_back({world.component_id<Alpha>(), &alpha});
            }
            if (random.next_bool()) {
                beta = random_beta(random);
                expected.beta = beta;
                values.push_back({world.component_id<Beta>(), &beta});
            }
            if (random.next_bool()) {
                gamma = random_gamma(random);
                expected.gamma = gamma;
                values.push_back({world.component_id<Gamma>(), &gamma});
            }
            if (random.next_bool()) {
                expected.marker = true;
                values.push_back({world.component_id<Marker>(), &marker});
            }
            const Entity created = world.create_from(values);
            REQUIRE(created == predicted);
        } else if (choice < 40) {
            const Entity handle = pick_live().handle;
            REQUIRE(world.destroy(handle));
            model.destroy(handle);
            stale.push_back(handle);
        } else if (choice < 65) {
            ModelEntity& target = pick_live();
            switch (random.bounded(4)) {
            case 0:
                target.alpha = random_alpha(random);
                REQUIRE(world.add(target.handle, *target.alpha));
                break;
            case 1:
                target.beta = random_beta(random);
                REQUIRE(world.add(target.handle, *target.beta));
                break;
            case 2:
                target.gamma = random_gamma(random);
                REQUIRE(world.add(target.handle, *target.gamma));
                break;
            default:
                target.marker = true;
                REQUIRE(world.add(target.handle, Marker{}));
                break;
            }
        } else if (choice < 85) {
            ModelEntity& target = pick_live();
            switch (random.bounded(4)) {
            case 0:
                CHECK(world.remove<Alpha>(target.handle) == target.alpha.has_value());
                target.alpha.reset();
                break;
            case 1:
                CHECK(world.remove<Beta>(target.handle) == target.beta.has_value());
                target.beta.reset();
                break;
            case 2:
                CHECK(world.remove<Gamma>(target.handle) == target.gamma.has_value());
                target.gamma.reset();
                break;
            default:
                CHECK(world.remove<Marker>(target.handle) == target.marker);
                target.marker = false;
                break;
            }
        } else {
            ModelEntity& target = pick_live();
            const Alpha alpha = random_alpha(random);
            const bool stored = world.set(target.handle, alpha);
            CHECK(stored == target.alpha.has_value());
            if (stored) {
                target.alpha = alpha;
            }
        }
        if ((operation + 1) % compare_interval == 0) {
            compare(world, model);
            for (const Entity handle : stale) {
                if (!model.live().contains(handle.index) || model.live().at(handle.index).handle != handle) {
                    REQUIRE_FALSE(world.alive(handle));
                }
            }
            stale.clear();
        }
    }
    compare(world, model);
}
