#pragma once

#include "ChessUiStyle.h"
#include "Widget.h"

// Invisible interactive hit target allowing custom-drawn screens to reuse standard widget hit-testing and interaction bounds.
class UiRegion : public Widget
{
public:
    explicit UiRegion(UiRect frame = { })
    {
        setPointerBehavior(PointerBehavior::Click);
        setFrame(frame);
    }

    // The scroll area distinguishes a tap from a drag, then activates this same keyboard binding.
    void deferTapToParent() { setPointerBehavior(PointerBehavior::Passive); }

    KysChess::ChessUiStyle::ControlState interaction() const
    {
        return {.hovered = enabled() && pointerOver(), .focused = hasKeyboardFocus(), .disabled = !enabled()};
    }
};

// Placed behind other widgets so empty screen areas share the same pointer capture and click-commit path.
class UiCanvasRegion : public UiRegion
{
public:
    void layout() override
    {
        auto* engine = Engine::getInstance();
        setFrame({ 0, 0, engine->getUIWidth(), engine->getUIHeight() });
    }
};
