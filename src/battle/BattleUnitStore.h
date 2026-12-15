#ifndef KYS_SRC_BATTLE_BATTLE_UNIT_STORE_H
#define KYS_SRC_BATTLE_BATTLE_UNIT_STORE_H

#include "../BattleUnitIdentity.h"
#include "BattleOperation.h"
#include "BattleTypes.h"
#include "BattleUnitValues.h"

#include <array>
#include <map>
#include <string>

namespace KysChess::Battle
{

struct BattleDamageUnitState;
class BattleRuntimeUnits;

struct BattleGridTransform
{
    double tileWidth = 0.0;
    int coordCount = 0;

    Point toGrid(Pointf position) const;
};

struct BattleStride
{
    Pointf direction;
    Pointf displacement;
    int pausedFrames{};

    void pause()
    {
        // Only carry an established heading across a brief stop, never a partial step.
        constexpr int maxFrames = 3;
        displacement = {};
        if (direction.norm() > 0.01f && ++pausedFrames > maxFrames)
            *this = {};
    }

    void advance(Pointf step, double tileWidth)
    {
        pausedFrames = 0;
        // Opposing corrections cancel. Keep the previous heading through small steering changes.
        displacement += step;
        const auto distance = displacement.norm();
        if (distance < tileWidth * 0.5) return;
        constexpr double cos45 = 0.7071067811865476;
        const auto dot = direction.x * displacement.x + direction.y * displacement.y;
        if (dot <= cos45 * direction.norm() * distance)
            direction = displacement;
        displacement = {};
    }
};

struct BattleRuntimeUnit
{
    int id = -1;
    int cloneSourceUnitId = -1;
    int realRoleId = -1;
    std::string name;
    int headId = -1;
    std::array<int, 5> fightFrames{};
    std::string skillNames;
    int team = 0;
    bool alive = true;
    int feignedDeathFrames = 0;
    BattleUnitVitals vitals;
    BattleUnitStats stats;
    BattleUnitMotion motion;
    BattleUnitAnimationState animation;
    bool haveAction = false;
    BattleOperationType operationType = BattleOperationType::None;
    int operationCount = 0;
    int physicalPower = 0;
    int invincible = 0;
    int shield = 0;
    std::map<int, int> actPropertiesByMagicType;
    Point grid;
    bool canAttack = true;
    double reach = 0.0;
    CombatStyle style = CombatStyle::Melee;
    int star = 1;
    int cost = 0;
    int weaponId = -1;
    int armorId = -1;
    int chessInstanceId = -1;

    // Combat facing also determines hit shaping and cast aim. Only the sprite turns while walking.
    BattleStride stride;

    Pointf spriteFacing() const
    {
        if (alive && !haveAction && animation.actType < 0 && stride.direction.norm() > 0.01f)
            return stride.direction;
        return motion.facing;
    }

    BattleUnitIdentity identity() const
    {
        return { id, realRoleId, team, headId, name };
    }
};

constexpr double BattleRuntimeMoveSpeedDivisor = 22.0;

int findNearestEnemyUnitId(const BattleRuntimeUnits& units, int sourceUnitId);
int findFarthestEnemyUnitId(const BattleRuntimeUnits& units, int sourceUnitId);
BattleUnitState makeBattleMovementPlanUnit(const BattleRuntimeUnit& unit, double moveSpeedDivisor);

}  // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_UNIT_STORE_H
