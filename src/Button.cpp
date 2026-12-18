#include "Button.h"

void Button::draw()
{
    auto state = interaction();
    state.primary = primary_;
    state.selected = selected;
    state.destructive = destructive;
    state.action = action;
    state.quiet = action && state.disabled;
    KysChess::ChessUiStyle::controlButton(bounds(), text, font_size_, state, icon_);
}
