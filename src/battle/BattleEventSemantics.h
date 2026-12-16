#pragma once

#include <cstdint>

namespace KysChess::Battle
{

inline constexpr int BattlePresentationCurrentFrame = -1;

enum class BattleStatusSemanticId : std::int16_t
{
    None = -1,
    Hitstun = 1,
    Stun = 2,
    Poison = 3,
    Bleed = 4,
    MpBlocked = 6,
    BlockedByInvincible = 7,
    DeathPrevented = 9,
    ExecuteTriggered = 10,
    Knockback = 11,
    EnemyTopAttackDebuff = 12,
    EnemyTopDefenceDebuff = 20,
    MagicPointsDrained = 13,
    PoisonPayload = 14,
    BlockedByDualWield = 15,
    LethalRecoverySucceeded = 16,
    LethalRecoveryFailed = 17,
    RecoveryUltimateCommitted = 18,
    RecoveryUltimateSkipped = 19,
    TrueQi = 21,
    BattleSpirit = 22,
    AttributeModifier = 23,
    DamageModifier = 24,
    HealModifier = 25,
    ResourceChanged = 26,
    AreaCreated = 27,
    AreaRefreshed = 28,
    AreaRemoved = 29,
    StatusConsumed = 30,
    StatusRemoved = 31,
    DamageAbsorption = 32,
    DamageAbsorptionEnded = 33,
    AttackCopied = 34,
    FreeCast = 35,
    Revived = 36,
    FeignedDeathStarted = 37,
};

enum class BattleResourceSemanticId : std::int16_t
{
    None = -1,
    HitPoints = 1,
    MagicPoints = 2,
    Shield = 3,
    Cooldown = 4,
    Attack = 5,
    Invincibility = 6,
    StatusShield = 7,
    StaggerShield = 8,
    ControlImmunity = 9,
};

}
