#pragma once

#include "../Point.h"
#include "BattleAttackForm.h"
#include "BattleCommonVfx.h"
#include "BattleEventSemantics.h"
#include "BattlePresentationStyle.h"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace KysChess::Battle
{

enum class BattleVisualEventType
{
    FloatingText,
    RoleEffect,
    DamageNumber,
    CameraFocus,
    RoleAttackEcho,
    ProjectileSpawned,
    ProjectileMoved,
    ProjectileHit,
    ProjectileExpired,
    ProjectileTargetLost,
    ProjectileCleared,
    ProjectileBounced,
    PullContact,
    ReturnWind,
    FrostBreak,
    BlinkDeparture,
    BlinkReturn,
    Disarm,
    LeafMiss,
    TransferTrail,
    BladeParry,
};

enum class BattleRoleEffectType : std::uint8_t
{
    Standard,
    StatusCue,
    GuardianCue,
    FireCue,
};

enum class BattleProjectileLaunch : std::uint8_t
{
    Cast,
    FollowUp,
    Bounce,
};

struct BattleVisualEvent
{
    BattleVisualEventType type = BattleVisualEventType::FloatingText;
    BattleRoleEffectType roleEffectType = BattleRoleEffectType::Standard;
    int frame = BattlePresentationCurrentFrame;
    int sourceUnitId = -1;
    int targetUnitId = -1;
    int amount = 0;
    int durationFrames = 0;
    int effectId = -1;
    int textSize = 0;
    int criticalMultiplier = 0;
    int textMotionType = 0;
    std::string text;
    std::string skillName;
    std::vector<BattleLogTextSegment> segments;
    BattlePresentationColor color;
    Pointf position;
    int visualEffectId = -1;
    std::optional<BattleCommonVfx> commonVfx;
    Pointf velocity;
    int operationKind = -1;
    int animationActType = -1;
    int impactEffectSoundId = -1;
    int impactUnitShake = 0;
    int impactSceneShake = 0;
    bool impactRumble = false;
    bool through = false;
    int skillId = -1;
    int skillMagicType = -1;
    bool ultimateCast{};
    bool fixedWorldPosition{};
    BattleProjectileLaunch launch = BattleProjectileLaunch::Cast;
    int jointCasterId = -1;
    float meleeSplashRadius{};
    float frostSpreadRadius{};
    float fanSlope = BattleAttackTagConfig{}.fan.slope;
    BattleAttackForm attackForm{};
    Pointf travelOrigin;
    Pointf travelTarget;
};

enum class BattleAreaVisualStyle : std::uint8_t
{
    Sand,
    ProtectiveWard,
    Fire,
};

struct BattleAreaPresentation
{
    int areaId = -1;
    int sourceUnitId = -1;
    int sourceTeam = -1;
    Pointf center;
    int radiusUnits{};
    double tileWidth{};
    BattleAreaVisualStyle style{};
    int createdFrame{};
    int expiresFrameExclusive{};
    int pulseIntervalFrames{};
};

}
