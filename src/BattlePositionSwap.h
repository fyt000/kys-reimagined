#ifndef KYS_SRC_BATTLE_POSITION_SWAP_H
#define KYS_SRC_BATTLE_POSITION_SWAP_H

#include "BattleSceneControls.h"
#include "UiScreen.h"

#include <optional>
#include <string>
#include <vector>

class BattleSceneHades;

class BattlePositionSwap final : public UiScreen<bool>
{
public:
    explicit BattlePositionSwap(BattleSceneHades& scene);
    ~BattlePositionSwap() override;

private:
    void draw() override;
    void drawTopmostOverlay() override;
    PointerResult onPointerEvent(const PointerEvent& event) override;
    BattleControlLayout controls() const;
    int pieceAt(UiPoint point) const;
    void inspect(int id);
    void release(int target);
    void drawGuide(bool draggingAlly);

    static constexpr UiRect guideFrame_{16, 8, 1248, 48};
    BattleSceneHades& scene_;
    std::vector<int> allies_;
    std::optional<FormationGesture> gesture_;
    UiPoint pointer_{};
    int dropTarget_ = -1;
    std::string lastSwap_;
};

#endif // KYS_SRC_BATTLE_POSITION_SWAP_H
