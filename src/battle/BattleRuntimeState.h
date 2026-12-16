#pragma once

#include "BattleAreaEffectSystem.h"
#include "BattleAttackSystem.h"
#include "BattleCastLifecycle.h"
#include "BattleDamageQueue.h"
#include "BattleEffectCommandSystem.h"
#include "BattleEffectIntegrationState.h"
#include "BattleHealSystem.h"
#include "BattleHitResolver.h"
#include "BattleLimits.h"
#include "BattleMovementPhysics.h"
#include "BattleOutcome.h"
#include "BattleRescueCounterAttackConfig.h"
#include "BattleRescueRepositionSystem.h"
#include "BattleRuntimeActions.h"
#include "BattleRuntimeQueues.h"
#include "BattleRuntimeRandom.h"
#include "BattleRuntimeUnits.h"
#include "BattleStatusSystem.h"
#include "BattleTypes.h"
#include <map>
#include <set>
#include <string>
#include <utility>

namespace KysChess::Battle
{

// Persistent battle facts live here. One-frame queues and presentation accumulation
// belong in BattleFrameContext (battle core pipeline). Do not add cached copies of
// combo/status/action facts here unless all mutations to the source fact update the
// cache through the same owner.
struct BattleRuntimeState
{
    BattleGridTransform gridTransform;
    BattleRuntimeUnits units;
    BattleMovementState movement;
    BattleAttackState attacks;
    BattleCastLifecycle castLifecycle;
    BattleHealRuntimeState heals;
    BattleRuntimeRandom random;
    BattleRuntimeRandom talentRandom;
    BattleAreaEffectState areas;
    BattleEffectRuleStore effectRules;
    BattleEffectCommandRuntimeState effectCommands;
    BattleEffectIntegrationRuntimeState effectIntegration;
    std::map<std::pair<EffectSourceKind, int>, std::string> effectSourceNames;
    std::set<int> antiComboIds;

    struct DamageState
    {
        bool sortPendingDamageByDefenderMagnitude = false;
        std::map<int, BattleDamagePresentationStyle> presentationStylesByDefender;
    } damage;

    struct StatusState
    {
        BattleStatusSystemConfig config;
    } status;

    struct RescueState
    {
        BattleRescueRepositionSystem reposition;
        double executeUnattendedRadius = 0.0;
        BattleFrameRescueCounterAttackConfig counterAttack;
    } rescue;

    struct BattleResultState
    {
        bool ended = false;
        int winningTeam = -1;
        bool eventEmitted = false;
        int endedFrame = -1;
        BattleOutcome outcome = BattleOutcome::InProgress;
    } result;

    int maximumFrames = kBattleFrameLimit;

    struct MovementPhysicsState
    {
        BattleMovementPhysicsConfig config;
        BattleMovementPhysicsTerrain terrain;
    } movementPhysics;

    BattleRuntimeActions action;

    BattleProjectileFollowUpContext projectileFollowUps;
    BattleNextFrameQueues nextFrame;
};

}
