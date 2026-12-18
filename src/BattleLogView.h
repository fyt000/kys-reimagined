#pragma once

#include "BattleLogViewModel.h"
#include "Button.h"
#include "UiScreen.h"
#include "UiScrollArea.h"

class BattleLogView final : public UiScreen<>
{
public:
    explicit BattleLogView(BattleLogViewModel model, UiAction togglePause = {});
    void update(BattleLogViewModel model);

private:
    void draw() override;
    bool onNavigate(UiNavigation nav) override { return body_->scroll(nav); }
    void rebuildEntries();

    BattleLogViewModel model_;
    BattleLogFilter filter_;
    UiScrollArea* body_{};
    std::vector<std::size_t> visible_;
    std::vector<std::pair<BattleLogEntryCategory, Button*>> categories_;
    Button* reset_{};
    Button* follow_{};
    Button* pause_{};
};
