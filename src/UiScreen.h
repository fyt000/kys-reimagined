#pragma once

#include "UiInput.h"
#include "Widget.h"

template<class Result = std::monostate>
class UiScreen : public Widget
{
public:
    using Decision = Result;

    using Widget::Widget;

    // Delivery is posted, so the caller finishes its current action before the screen is unmounted.
    void complete(Result result = {}) { completion_.offer(std::move(result)); }
    UiAction resultAction(Result result = {})
    {
        return [this, value = std::move(result)] { complete(value); };
    }

private:
    friend class UiFlow;
    bool awaitingResult() const final { return completion_.waiting(); }
    UiInput<Result> completion_;
};
