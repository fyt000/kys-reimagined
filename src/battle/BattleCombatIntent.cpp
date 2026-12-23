#include "BattleCombatIntent.h"

#include "../ChessBattleEffectTypes.h"

#include <algorithm>

namespace KysChess::Battle
{

BattleSkillDeliverySettings battleSkillDeliverySettings(
    BattleAttackForm form, int travelUnits, int projectileSpeedPct, const CastDeliveryAction* rangeOverride)
{
    BattleSkillDeliverySettings settings{form, travelUnits, projectileSpeedPct};
    if (!rangeOverride)
        return settings;
    if (rangeOverride->rangeMode == CastRangeMode::Melee)
    {
        settings.form = BattleAttackForm::Melee;
        settings.travelUnits = 180;
    }
    else if (rangeOverride->rangeMode == CastRangeMode::Fan)
    {
        settings.form = BattleAttackForm::Fan;
    }
    else if (rangeOverride->rangeMode == CastRangeMode::Ranged)
    {
        settings.form = BattleAttackForm::Ranged;
        if (rangeOverride->travelUnitsOverride > 0)
            settings.travelUnits = rangeOverride->travelUnitsOverride;
        else if (form == BattleAttackForm::Melee || form == BattleAttackForm::Ring)
            settings.travelUnits = std::max(travelUnits, DefaultForcedRangedTravelUnits);
    }
    if (rangeOverride->projectileSpeedPct > 0)
        settings.projectileSpeedPct = rangeOverride->projectileSpeedPct;
    return settings;
}

}  // namespace KysChess::Battle
