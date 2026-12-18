#pragma once

#include "UiRegion.h"

class Button final : public UiRegion
{
public:
    using Icon = KysChess::ChessUiStyle::Icon;
    Button(std::string text, UiRect frame, int size = 20, bool primary = false, std::optional<Icon> icon = {}) :
        UiRegion(frame), text(std::move(text)), font_size_(size), primary_(primary), icon_(icon) {}

    std::string text;
    bool destructive{}, selected{}, action{};

private:
    void draw() override;
    int font_size_;
    bool primary_;
    std::optional<Icon> icon_;
};
