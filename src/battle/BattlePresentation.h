#pragma once

#include "BattleGameplayEvent.h"
#include "BattleLogEvent.h"
#include "BattleVisualEvent.h"
#include <string>
#include <vector>

namespace KysChess::Battle
{

std::string criticalMultiplierLabel(int criticalMultiplier);

struct BattleFrameRumbleEvent
{
    int lowFrequency{};
    int highFrequency{};
    int durationMs{};
};

struct BattlePresentationFrame
{
    int frame = 0;
    std::vector<BattleGameplayEvent> gameplayEvents;
    std::vector<BattleLogEvent> logEvents;
    std::vector<BattleVisualEvent> visualEvents;
    std::vector<BattleAreaPresentation> areas;
    std::vector<int> attackSoundIds;
    std::vector<BattleFrameRumbleEvent> rumbles;
    int blinkSoundCount{};
};

}
