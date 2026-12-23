#ifndef KYS_SRC_BATTLE_BATTLE_MOVEMENT_H
#define KYS_SRC_BATTLE_BATTLE_MOVEMENT_H

#include "BattleGeometry.h"

#include <memory_resource>
#include <span>

namespace KysChess::Battle
{

enum class MoveBlockReason
{
    None,
    Wall,
    Ally,
    Enemy,
    Reservation,
};

enum class MovementAction
{
    Hold,
    Move,
    Dash,
    AttackReady,
};

enum class MovementPhysicsStep
{
    Pending,
    Advanced,
    MovementDash,
};

// A frame starts with all living fighters in roster order. Physics updates
// their poses first, then tactical movement runs in engagement order.
struct BattleMovementUnit
{
    int id = -1;
    int team{};
    Pointf startPosition;
    bool wasKnockedBack{};
    bool wasActionDashing{};
    BattleMovementPhysicsState motion;
    BattleMovementAgentState agent;
    double speed{};
    double reach{};
    CombatStyle style = CombatStyle::Melee;
    bool taXue{};
    bool closeSlide{};
    bool blink{};
    bool immobilized{};
    bool retreat{};
    double retreatWithin{};
    bool canAttack = true;
    bool canRepositionDuringCooldown{};
    MovementPhysicsStep physicsStep = MovementPhysicsStep::Pending;
    MovementAction action = MovementAction::Hold;
    MoveBlockReason blockReason = MoveBlockReason::None;
    bool approachingTarget{};
    std::optional<BattleMovementYieldRequest> pendingYield;
};

bool battleMovementTaXueUnstable(bool taXue, const BattleMovementPhysicsState& physics);

void planMovement(BattleMovementState& state, std::span<BattleMovementUnit> units,
    std::pmr::memory_resource* memory = std::pmr::get_default_resource());

}    // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_MOVEMENT_H
