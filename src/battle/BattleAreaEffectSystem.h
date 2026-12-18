#pragma once

#include "../ChessBattleEffectTypes.h"
#include "../Point.h"

#include <optional>
#include <vector>

namespace KysChess::Battle
{

struct BattleLogEvent;
struct BattleRuntimeState;
struct BattleRuntimeUnit;
class BattleRuntimeUnits;

struct BattleAreaGeometry
{
    AreaShape shape{};
    int radiusTiles{};
    int squareSideTiles{};
};

// Dispatch resolves amounts, time and impact position. An aura has no fixed
// position and follows its owner, including after a teleport.
struct BattleAreaEffect
{
    int id = -1;
    EffectSourceBinding source;
    EffectRuleId ruleId;
    int targetTeamDomain = -1;
    BattleAreaGeometry geometry;
    std::optional<Pointf> fixedPosition;
    int createdFrame{};
    int expiresFrameExclusive{};
    AreaSourceDeathPolicy sourceDeath{};
    AreaMergePolicy merge{};
    std::vector<AreaModifier> modifiers;

    bool activeAt(int frame) const { return createdFrame <= frame && frame < expiresFrameExclusive; }
    Pointf center(const BattleRuntimeUnits& units) const;
    bool contains(const BattleRuntimeState& state, const BattleRuntimeUnit& unit) const;
};

struct BattleAreaEffectState
{
    int nextAreaId{};
    // Append in ID order. Refresh in place so ties keep the earliest zone.
    std::vector<BattleAreaEffect> active;
};

struct BattleAreaAttackSpawnModifiers
{
    std::optional<bool> tracking;
    std::optional<int> speedPct;
};

struct BattleAreaDamageRedirect
{
    int guardianUnitId{};
    int reductionPct{};
};

enum class BattleAreaChange { Created, Refreshed, Replaced, Expired, SourceDied };

int createArea(BattleRuntimeState& state, BattleAreaEffect area, std::vector<BattleLogEvent>* logs = nullptr);
void removeExpiredAreas(BattleRuntimeState& state, int frame, std::vector<BattleLogEvent>& logs);
void removeAreasForSourceDeath(BattleRuntimeState& state, int sourceUnitId, std::vector<BattleLogEvent>& logs);

int areaAttributeDelta(const BattleRuntimeState& state, int unitId, BattleAttribute attribute);
int areaOutgoingDamagePctDelta(const BattleRuntimeState& state, int sourceUnitId, BattleDamageKind kind);
std::optional<BattleAreaDamageRedirect> areaDamageRedirect(const BattleRuntimeState& state, int unitId);
BattleAreaAttackSpawnModifiers areaAttackSpawnModifiers(const BattleRuntimeState& state, int sourceUnitId);
bool areaBlocksForcedMovement(const BattleRuntimeState& state, int targetUnitId, ForceMoveDirection direction);

}  // namespace KysChess::Battle
