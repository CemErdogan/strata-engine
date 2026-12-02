#pragma once

#include <memory>
#include <type_traits>
#include <utility>

namespace strata::core {

template <typename Signature>
class MoveOnlyFunction;

template <typename Result, typename... Args>
class MoveOnlyFunction<Result(Args...)> {
public:
    MoveOnlyFunction() = default;

    template <typename Callable>
        requires(!std::is_same_v<std::remove_cvref_t<Callable>, MoveOnlyFunction> &&
                 std::is_invocable_r_v<Result, Callable&, Args...>)
    MoveOnlyFunction(Callable&& callable)
        : target_(std::make_unique<Model<std::remove_cvref_t<Callable>>>(
              std::forward<Callable>(callable))) {}

    MoveOnlyFunction(MoveOnlyFunction&&) noexcept = default;
    MoveOnlyFunction& operator=(MoveOnlyFunction&&) noexcept = default;
    MoveOnlyFunction(const MoveOnlyFunction&) = delete;
    MoveOnlyFunction& operator=(const MoveOnlyFunction&) = delete;

    explicit operator bool() const noexcept { return target_ != nullptr; }

    Result operator()(Args... args) { return target_->invoke(std::forward<Args>(args)...); }

private:
    struct Concept {
        virtual ~Concept() = default;
        virtual Result invoke(Args... args) = 0;
    };

    template <typename Callable>
    struct Model final : Concept {
        explicit Model(Callable&& callable) : callable_(std::move(callable)) {}
        explicit Model(const Callable& callable) : callable_(callable) {}
        Result invoke(Args... args) override { return callable_(std::forward<Args>(args)...); }
        Callable callable_;
    };

    std::unique_ptr<Concept> target_;
};

}
