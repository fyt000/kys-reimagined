#include "BattleResourceRules.h"

#include "BattleRuntimeEffects.h"
#include "BattleRuntimeState.h"

#include <algorithm>
#include <cassert>
#include <cstdint>

namespace KysChess::Battle
{

int restoreBattleHp(BattleRuntimeState& state, BattleRuntimeUnitRecord& target, int amount, int limit)
{
    assert(amount >= 0 && limit >= 0);
    auto& vitals = target.vitals;
    if (!target.alive || vitals.hp >= vitals.maxHp) return 0;

    const auto modifiers = BattleStatusSystem::persistentModifiers(target.status);
    const int received = static_cast<int>(std::int64_t{amount} * modifiers.healingReceivedPct / 100);
    const int restored = std::min({received, limit, vitals.maxHp - vitals.hp});
    vitals.hp += restored;
    if (restored > 0 && target.status.has(BattleStatusKind::Ice))
    {
        target.status.clear(BattleStatusKind::Ice);
        target.synergy.melted = true;
    }

    // Replay order counts eligible heal attempts and successful applications separately.
    ++state.effectIntegration.nextEventOrdinal;
    if (restored > 0) ++state.effectIntegration.nextEventOrdinal;
    return restored;
}

int changeBattleMp(const BattleRuntimeState& state, BattleRuntimeUnitRecord& target, int delta, int recoveryLimit)
{
    auto& vitals = target.vitals;
    if (delta > 0)
    {
        if (target.mpBlocked() || vitals.mp == vitals.maxMp) return 0;
        const int bonus = effectAdjustedAttribute(state, target.id, BattleAttribute::MpRecoveryBonus, 0);
        assert(bonus >= 0);
        // Keep the original floating-point rounding, limiting the gain before narrowing.
        const double gain = delta * (1.0 + bonus / 100.0);
        delta = static_cast<int>(std::min<double>(gain, std::min(recoveryLimit, vitals.maxMp - vitals.mp)));
    }
    const int before = vitals.mp;
    vitals.mp = std::max(0, before + delta);
    return vitals.mp - before;
}

}  // namespace KysChess::Battle
