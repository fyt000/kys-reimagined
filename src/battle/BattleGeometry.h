#ifndef KYS_SRC_BATTLE_BATTLE_GEOMETRY_H
#define KYS_SRC_BATTLE_BATTLE_GEOMETRY_H

#include "BattleTypes.h"

namespace KysChess::Battle
{

struct BattleCastGeometry;
struct BattleAttackTagConfig;
enum class BattleAttackForm;

double battleAttackReach(
    BattleAttackForm form,
    int selectDistance,
    const BattleMovementConfig& movement,
    const BattleCastGeometry& cast,
    const BattleAttackTagConfig& tags,
    double meleeAttackHitRadius);

BattleMovementConfig makeBattleMovementConfig(double tileWidth, double maxRangedReach,
    double meleeAttackEffectOffset, double meleeAttackHitRadius);

}    // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_GEOMETRY_H
