#pragma once

#include "../ChessDamageKind.h"
#include "BattleEventSemantics.h"
#include "BattlePresentationStyle.h"
#include <string>
#include <vector>

namespace KysChess::Battle
{

enum class BattleLogEventType
{
    Damage,
    Heal,
    Status,
    UnitDied,
    BattleEnded,
};

enum class BattleLogCategory
{
    Status,
    Cast,
};

enum class BattleLogPerspective
{
    Targeted,
    SourceOnly,
};

struct BattleLogEvent
{
    BattleLogEventType type = BattleLogEventType::Status;
    int frame = BattlePresentationCurrentFrame;
    int sourceUnitId = -1;
    int targetUnitId = -1;
    int amount = 0;
    BattleLogCategory category = BattleLogCategory::Status;
    BattleLogPerspective perspective = BattleLogPerspective::Targeted;
    std::vector<BattleLogTextSegment> segments;
    std::string skillName;
    int secondaryAmount = 0;
    int previousAmount = 0;
    int newAmount = 0;
    int effectId = -1;
    int skillId = -1;
    BattleStatusSemanticId statusId = BattleStatusSemanticId::None;
    BattleResourceSemanticId resourceId = BattleResourceSemanticId::None;
    int semanticSourceTeam = -1;
    std::string semanticSourceKind;
    std::string semanticSourceName;
    int stackCount{};
    BattleDamageKind damageKind{};
    int visualEffectId = -1;
};

}
