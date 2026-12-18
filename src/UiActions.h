#pragma once

#include "UiTask.h"
#include <concepts>
#include <functional>

// The receiver keeps this callable alive across suspension, even if it removes its own widget.
class UiAction
{
public:
    UiAction() = default;

    template<class F> requires (!std::same_as<F, UiAction>)
    UiAction(F fn) : invoke_([fn = std::move(fn)](const UiFlow& flow) mutable {
        if constexpr (std::invocable<F&, const UiFlow&>) return call(fn, flow);
        else return call(fn);
    }) {}

    explicit operator bool() const { return bool(invoke_); }
    UiTask<> operator()(const UiFlow& flow) const { return invoke_(flow); }

private:
    template<class F, class... Args>
    static UiTask<> call(F& fn, const Args&... args)
    {
        if constexpr (std::is_void_v<std::invoke_result_t<F&, const Args&...>>)
        {
            fn(args...);
            return boost::cobalt::noop{};
        }
        else return fn(args...);
    }

    std::function<UiTask<>(const UiFlow&)> invoke_;
};
