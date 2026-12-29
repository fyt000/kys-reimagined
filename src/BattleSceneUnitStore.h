#ifndef KYS_SRC_BATTLE_SCENE_UNIT_STORE_H
#define KYS_SRC_BATTLE_SCENE_UNIT_STORE_H

#include "BattleFightLayout.h"
#include "BattleFootwork.h"
#include "BattlePostBattleSummary.h"
#include "Point.h"
#include "battle/BattleFacing.h"
#include "battle/BattleRuntimeSession.h"

#include <array>
#include <cassert>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

struct TextureGroup;

struct PaperFacingState
{
    int bank = -1;
    int actType = -1;
    int frame{};
    int update(Pointf direction, Pointf forward, Pointf right, int nextActType, int nextFrame);
};

struct BattleFallenPose
{
    BattleFallenPose(Pointf position, Pointf velocity, Pointf facing);
    void observeLanding(Pointf position);

    // Classic keeps its four-way drawing from the impact. Paper can follow the exact landing bearing.
    KysChess::Battle::FallenFacing impact;
    Pointf direction;
    std::optional<Pointf> launch;

    // The pose and arena are fixed once the slide ends. Camera orbits reuse this floor placement.
    struct Placement
    {
        Pointf center;
        bool paper;
        Pointf offset;
    };
    mutable std::optional<Placement> placement;
};

struct BattleSceneUnitPresentationState
{
    static constexpr int HpTrailHoldFrames = 18;
    static constexpr float HpTrailDrainFractionPerFrame = 0.025f;
    static constexpr int MpFullFlashFrames = 12;

    int unitId = -1;
    int shake = 0;
    BattleFightLayout fightLayout{};
    std::array<int, BattleFightLayout::StyleCount> meleeContactFrames{};
    std::optional<int> meleeReleaseFrame;
    TextureGroup* fightGroup{};
    float classicRoleInfoAnchorZ{};
    float paperRoleInfoAnchorZ{};
    mutable PaperFacingState paperFacing;
    BattleFootwork footwork;
    int combatRevealFrames{ };
    int previousHp{};
    float hpTrail{};
    int hpTrailHoldFrames = 0;
    bool wasMpFull = false;
    int mpFullFlashFrames = 0;
    std::optional<BattleFallenPose> fallenPose;
    std::optional<KysChess::Battle::BattleMovementPhysicsState> postBattleMotion;

    int fightFrame(const KysChess::Battle::BattleRuntimeUnit& unit) const;
    void updateHudMetrics(int hp, int maxHp, int mp, int maxMp);
    void advanceHudMetrics(int hp, int maxHp);
};

class BattleSceneUnitStore
{
public:
    std::vector<int> initialize(const KysChess::Battle::BattleRuntimeSession& runtimeSession);
    std::vector<int> synchronizeRuntimeUnits();
    void resetPaperFacing();

    const BattleSceneUnitPresentationState& requirePresentation(int unitId) const;
    BattleSceneUnitPresentationState& requirePresentation(int unitId);
    const KysChess::Battle::BattleRuntimeUnit& requireRuntimeUnit(int unitId) const;
    Pointf presentationPosition(int unitId) const;
    void advancePostBattleMotion();

    auto runtimeUnits() const
    {
        assert(runtime_session_ != nullptr);
        return runtime_session_->runtimeUnits();
    }

    float projectileSpawnOffset() const
    {
        assert(runtime_session_);
        return static_cast<float>(runtime_session_->runtime().castGeometry.projectileSpawnOffset);
    }

    void setUnitShake(int unitId, int shake);
    void setFightFrames(int unitId, BattleFightLayout layout, std::string_view meleeContacts);
    void decreaseTransientPresentationState();
    void updateCombatVisibility(std::span<const KysChess::Battle::BattleGameplayEvent> events);
    bool combatVisible(int unitId) const;
    BattlePostBattleSummary makePostBattleSummary(int battleResult) const;
    static BattlePostBattleSummary makePostBattleSummary(
        const KysChess::Battle::BattleRuntimeSession& runtime, int battleResult);

private:
    const KysChess::Battle::BattleRuntimeSession* runtime_session_ = nullptr;
    int presentation_frame_{};
    std::vector<BattleSceneUnitPresentationState> presentation_;
};

#endif // KYS_SRC_BATTLE_SCENE_UNIT_STORE_H
