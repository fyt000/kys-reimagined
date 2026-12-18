#ifndef KYS_SRC_BATTLE_BATTLE_ATTACK_DELIVERY_H
#define KYS_SRC_BATTLE_BATTLE_ATTACK_DELIVERY_H

#include "BattleAttackForm.h"

namespace KysChess::Battle
{

enum class BattleAttackCastSubrequestKind
{
    None,
    SkillHit,
    DashHit,
    DashFollowUpSkill,
    MeleeSplash,
    ExtraProjectile,
    DualWieldFollowUp,
};

enum class BattleAttackDelivery
{
    Contact,
    Projectile,
    Effect,
};

struct BattleExecuteContact
{
    bool mainHit{};
    bool secondaryHit{};

    bool allows(bool mainProjectile) const { return mainProjectile ? mainHit : secondaryHit; }
    bool operator==(const BattleExecuteContact&) const = default;
};

enum class BattleProjectilePayloadKind
{
    Combat,
    ScriptedDamage,
    ScriptedControl,
};

enum class BattleAttackReflectionLineageKind
{
    Ordinary,
    ReflectedReturn,
};

}    // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_ATTACK_DELIVERY_H
