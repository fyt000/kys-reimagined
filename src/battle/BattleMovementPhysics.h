#ifndef KYS_SRC_BATTLE_BATTLE_MOVEMENT_PHYSICS_H
#define KYS_SRC_BATTLE_BATTLE_MOVEMENT_PHYSICS_H

#include "BattleMovement.h"

#include <span>

namespace KysChess::Battle
{

void advanceMovementPhysics(BattleMovementPhysicsState& state, const BattleMovementState& world,
    int unitId, std::span<const BattleMovementUnit> obstacles = {});

inline constexpr float DeathKickImpactHeight = 36.0f;

bool needsCorpsePhysics(const BattleUnitMotion& motion);
double deathKickSpeed(int committedHpDamage);
Pointf deathKickVelocity(Pointf direction, int committedHpDamage);

}  // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_MOVEMENT_PHYSICS_H
