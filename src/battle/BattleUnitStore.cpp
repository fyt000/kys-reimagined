#include "BattleUnitStore.h"

#include "BattleAttackSystem.h"
#include "BattleMath.h"

#include <cassert>

namespace KysChess::Battle
{

void BattleCastSkillState::applyTo(BattleAttackPayload& attack) const
{
    attack.skillId = id;
    attack.skillName = name;
    attack.skillHurtType = hurtType;
    attack.skillMagicType = magicType;
    attack.skillAttackerActProperty = actProperty;
    attack.skillMagicPower = magicPower;
}

Point BattleGridTransform::toGrid(Pointf position) const
{
    assert(tileWidth > 0.0);
    assert(coordCount > 0);
    return battleIsometricGridPosition(position, coordCount, tileWidth);
}

}  // namespace KysChess::Battle
