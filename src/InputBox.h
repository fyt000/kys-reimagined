#pragma once

#include "TextInputState.h"
#include "UiScreen.h"

class InputBox : public UiScreen<std::optional<std::string>>
{
public:
    explicit InputBox(std::string title, int fontSize);

private:
    void draw() override;

    std::string title_;
    TextInputState& input_;
};
