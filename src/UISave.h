#pragma once

#include "UiScreen.h"

class UISave final : public UiScreen<bool>
{
public:
    enum class Mode { Load, Save };
    explicit UISave(Mode mode);
    bool tookOver() const { return tookOver_; }

private:
    UiTask<> replay(UiFlow ui, int slot);
    bool tookOver_{};
    void draw() override;
    Mode mode_;
};
