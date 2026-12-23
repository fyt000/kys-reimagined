#ifndef KYS_SRC_BATTLE_BATTLE_DAMAGE_QUEUE_H
#define KYS_SRC_BATTLE_BATTLE_DAMAGE_QUEUE_H

#include "BattleCastLifecycle.h"
#include "BattleDamageSystem.h"
#include "BattleEffectSystem.h"
#include "BattlePresentationStyle.h"

#include <cstdint>
#include <string>
#include <vector>

namespace KysChess::Battle
{

struct BattleDamagePresentation
{
    enum class Number { Hidden, Normal, Emphasized, StatusTick };
    Number number{};
    int criticalMultiplier{};
    std::optional<EffectSourceBinding> damageSource;
    std::string skillName;
    int skillId = -1;
    std::vector<BattleLogTextSegment> segments;
};

struct BattleContactEffects
{
    bool chill{};
    int windDamage{};
    Pointf windStart;
    Pointf windEnd;
    std::vector<int> windTargets;
};

struct BattlePendingDamageIntent
{
    BattleDamageRequest request;
    BattleDamagePresentation presentation;
    bool canTriggerDefenderBlock = false;
    bool creditsAttack{};
    CastWorkToken delayedCastWork;
    EffectDamageOrigin effectOrigin;
    // When non-zero, completing this damage releases subsequent commands in the same effect action sequence.
    std::uint64_t effectCommandContinuationId{};
    // Belongs to this contact only. Redirects and secondary damage have their own launch fallback.
    Pointf projectileImpactDirection;
    std::optional<BattleContactEffects> contactEffects;
    bool contactOnly{};

    const BattleAttackProvenance* creditedAttack() const
    {
        return creditsAttack ? effectDamageAttackProvenance(effectOrigin) : nullptr;
    }
};

}  // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_DAMAGE_QUEUE_H
