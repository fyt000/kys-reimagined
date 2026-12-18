#pragma once

#include "UiScreen.h"

class UISave final : public UiScreen<bool>
{
public:
    enum class Mode { Load, Save };
    explicit UISave(Mode mode);

private:
    void draw() override;
    Mode mode_;
};
