#include "battle/BattleRuntimeState.h"
#include "battle/BattlePresentation.h"
#include "EffectCommandTestHelpers.h"
#include "battle/BattleCore.h"
#include "ChessVfxIds.h"
#include "battle/BattleCoreEffects.h"
#include "battle/BattleMath.h"
#include "BattleCoreTestHelpers.h"

#include "BattleLogTestHelpers.h"
#include "BattleMovementTestHelpers.h"
#include "BattlePresentationTestHelpers.h"
#include "BattleRuntimeRecordTestHelpers.h"
#include "BattleRuntimeStateTestHelpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cassert>
#include <format>
#include <optional>
#include <string>
#include <vector>

using namespace KysChess::Battle;
using namespace KysChess::Battle::Test;
using namespace KysChess;
using namespace BattlePresentationTest;

namespace
{
BattlePresentationFrame runToRelease(BattleRuntimeState& state)
{
    const auto& caster = state.units.require(0);
    REQUIRE(caster.pendingCast);
    const int remaining = caster.pendingCast->castFrame - caster.animation.actFrame;
    for (int i = 0; i < remaining; ++i)
    {
        runBattleFrame(state);
        REQUIRE(caster.pendingCast);
    }
    auto release = runBattleFrame(state);
    REQUIRE_FALSE(caster.pendingCast);
    return release;
}
auto reversalRules()
{
    return namedRules(R"([{類型: 陰陽逆轉, 友軍數: 3, 生死符機率百分比: 100, 生死符幀數: 80,
        一星眩暈幀數: 13, 二星眩暈幀數: 23, 三星眩暈幀數: 33}])");
}
}  // namespace

TEST_CASE("Life-death seal refreshes, then stuns only after the holder releases an ultimate",
    "[battle][core][reversal]")
{
    const auto rules = reversalRules();
    for (int star : {1, 2, 3})
    {
        CAPTURE(star);
        auto state = rangedDuel();
        state.units.append({runtimeUnitSnapshot(2, 0, 100, {300, 100})});
        auto& plan = configureActionPlan(state);
        auto& holder = state.units.require(0);
        auto& source = state.units.require(1);
        source.star = star;
        state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = 777, .ownerUnitId = 1, .sourceTeam = 1}, rules);
        const auto cast = [&](int id, int magic, bool ultimate)
        {
            return dispatchEffects(state, {.ownerUnitId = id},
                ultimate ? EffectEvent::UltimateCommitted : EffectEvent::AttackCommitted,
                CastEventData{.provenance = CoreDetail::plannedEffectCastProvenance(id, magic, ultimate),
                    .targetUnitId = 1 - id});
        };
        const auto hit = [&](std::uint64_t castId, int target, bool ultimate = true, int potency = 10000)
        {
            const BattleAttackProvenance attack{
                .cast = {.rootCastId = BattleCastId{castId}, .castId = BattleCastId{castId},
                    .sourceUnitId = 1, .magicId = 777, .ultimate = ultimate,
                    .origin = ultimate ? CastOriginKind::Ultimate : CastOriginKind::Normal},
                .attackId = BattleAttackId{castId}, .rootAttack = true, .hitPotencyBasisPoints = potency};
            const auto commands = dispatchEffects(state, {.ownerUnitId = 1}, EffectEvent::MainHitBeforeDamage,
                AttackEventData{.provenance = attack, .targetUnitId = target});
            applyEffects(state, commands);
            return commands.size();
        };
        const auto seal = BattleStatusKind::LifeDeathSeal;
        CHECK(cast(1, 777, false).empty());
        CHECK(hit(1, 0, false) == 0);
        CHECK(hit(1, 2, true, 0) == 0);
        CHECK_FALSE(state.units.require(2).status.has(seal));
        seedStatusClock(source.status, BattleStatusKind::MpBlocked, 20);
        applyEffects(state, dispatchEffects(state, {.ownerUnitId = 1}, EffectEvent::AttackCommitted,
            CastEventData{.provenance = CoreDetail::plannedEffectCastProvenance(1, 777, true), .targetUnitId = 0}));
        CHECK_FALSE(source.status.has(BattleStatusKind::MpBlocked));
        CHECK_FALSE(holder.status.has(seal));
        CHECK(hit(2, 0) == 1);
        CHECK(hit(2, 0) == 0);
        CHECK(hit(2, 2) == 1);
        CHECK(state.units.require(2).status.has(seal));
        REQUIRE(holder.status.has(seal));
        for (int i = 0; i < 80; ++i) BattleStatusSystem::tick(state.units);
        CHECK_FALSE(holder.status.has(seal));
        CHECK(cast(0, plan.ultimateSkill.id, true).empty());
        holder.vitals.hp = 20;
        CHECK(hit(3, 0) == 1);
        REQUIRE(holder.status.has(seal));
        applyEffects(state, cast(0, plan.ultimateSkill.id, true));
        CHECK_FALSE(holder.status.has(seal));
        CHECK_FALSE(holder.status.has(BattleStatusKind::Stun));
        holder.vitals.hp = holder.vitals.maxHp;
        CHECK(hit(4, 0) == 1);
        BattleStatusSystem::tick(state.units);
        CHECK(hit(5, 0) == 1);
        CHECK(holder.status.remainingFrames(seal) == 80);
        CHECK(holder.status.statuses.size() == 1);
        CHECK(cast(0, plan.normalSkill.id, false).empty());
        holder.status.controlShield = 3;
        holder.vitals.mp = holder.vitals.maxMp;
        holder.animation = {};
        runBattleFrame(state);
        REQUIRE(holder.pendingCast);
        REQUIRE(holder.pendingCast->effectCast.provenance.ultimate);
        REQUIRE(holder.status.has(seal));
        CHECK_FALSE(holder.status.has(BattleStatusKind::Stun));
        const auto release = runToRelease(state);
        CHECK(std::ranges::any_of(release.gameplayEvents, [](const auto& event)
        {
            return event.type == BattleGameplayEventType::AttackSpawned && event.sourceUnitId == 0;
        }));
        CHECK(holder.vitals.mp == 0);
        CHECK_FALSE(holder.status.has(seal));
        CHECK(holder.status.remainingFrames(BattleStatusKind::Stun) == 10 * star);
        CHECK(cast(0, plan.ultimateSkill.id, true).empty());
    }
}

TEST_CASE("Reversal returns a seal before it can stun regardless of which side bound its rules first",
    "[battle][core][reversal]")
{
    for (int first : {0, 1})
    {
        CAPTURE(first);
        auto state = rangedDuel();
        const auto magic = configureActionPlan(state).ultimateSkill.id;
        // Isolate the returned debuff from the new projectile's own contact stun.
        state.units.require(1).invincible = 100;
        for (int id : {first, 1 - first})
            state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = magic,
                .ownerUnitId = id, .sourceTeam = id}, reversalRules());
        const BattleAttackProvenance attack{
            .cast = {.rootCastId = BattleCastId{42}, .castId = BattleCastId{42},
                .sourceUnitId = 1, .magicId = magic, .ultimate = true, .origin = CastOriginKind::Ultimate},
            .attackId = BattleAttackId{42}, .rootAttack = true};
        applyEffects(state, dispatchEffects(state, {.ownerUnitId = 1}, EffectEvent::MainHitBeforeDamage,
            AttackEventData{.provenance = attack, .targetUnitId = 0}));
        auto& caster = state.units.require(0);
        REQUIRE(caster.status.has(BattleStatusKind::LifeDeathSeal));
        caster.vitals.mp = caster.vitals.maxMp;
        caster.animation = {};
        runBattleFrame(state);
        runToRelease(state);
        CHECK_FALSE(caster.status.has(BattleStatusKind::LifeDeathSeal));
        CHECK_FALSE(caster.status.has(BattleStatusKind::Stun));
        const auto& enemy = state.units.require(1);
        CHECK_FALSE(enemy.status.has(BattleStatusKind::Stun));
        CHECK(enemy.status.has(BattleStatusKind::LifeDeathSeal));
    }
}

TEST_CASE("Yin-Yang reversal and Beiming transmission emit curved transfer trail visuals",
    "[battle][core][reversal][transmission][vfx]")
{
    auto state = rangedDuel();
    state.units.append({runtimeUnitSnapshot(2, 0, 100, {260, 120})});
    const auto magic = configureActionPlan(state).ultimateSkill.id;
    auto& caster = state.units.require(0);
    caster.star = 2;

    SECTION("Reversal emits one trail per cleansed ally toward their nearest enemy")
    {
        state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = magic,
            .ownerUnitId = 0, .sourceTeam = 0}, reversalRules());
        seedStatusClock(caster.status, BattleStatusKind::MpBlocked, 40);
        seedStatusClock(state.units.require(2).status, BattleStatusKind::MpBlocked, 40);
        caster.vitals.mp = caster.vitals.maxMp;
        caster.animation = {};
        runBattleFrame(state);
        const auto release = runToRelease(state);
        std::vector<BattleVisualEvent> trails;
        for (const auto& event : release.visualEvents)
            if (event.type == BattleVisualEventType::TransferTrail) trails.push_back(event);
        REQUIRE(trails.size() == 2);
        for (const auto& trail : trails)
        {
            CHECK(trail.visualEffectId == KysChess::VFX_SIX_YANG_PALM);
            CHECK(trail.targetUnitId == 1);
            CHECK_FALSE(trail.ultimateCast);
        }
        CHECK(trails[0].sourceUnitId == 0);
        CHECK(trails[1].sourceUnitId == 2);
    }

    SECTION("Beiming emits standard trails on full-MP cast and an emphasized trail on death inheritance")
    {
        state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = magic,
            .ownerUnitId = 0, .sourceTeam = 0}, namedRules("[{類型: 北冥傳功, 每星傳功上限: 1}]"));
        caster.vitals.mp = caster.vitals.maxMp;
        caster.animation = {};
        runBattleFrame(state);
        const auto release = runToRelease(state);
        const auto castTrail = std::ranges::find(release.visualEvents, BattleVisualEventType::TransferTrail,
            &BattleVisualEvent::type);
        REQUIRE(castTrail != release.visualEvents.end());
        CHECK(castTrail->visualEffectId == KysChess::VFX_BEIMING);
        CHECK(castTrail->sourceUnitId == 0);
        CHECK(castTrail->targetUnitId == 2);
        CHECK_FALSE(castTrail->ultimateCast);

        // Fatal damage triggers death inheritance and emits the emphasized inheritance trail.
        auto death = projectileBattle(500, 10);
        death.units.require(1).star = 2;
        death.units.append({runtimeUnitSnapshot(2, 1, 90, {500, 100})});
        death.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = 777,
            .ownerUnitId = 1, .sourceTeam = 1}, namedRules("[{類型: 北冥傳功, 每星傳功上限: 1}]", 710));
        const auto deathFrame = runBattleFrame(death);
        REQUIRE_FALSE(death.units.require(1).alive);
        const auto deathTrail = std::ranges::find(deathFrame.visualEvents, BattleVisualEventType::TransferTrail,
            &BattleVisualEvent::type);
        REQUIRE(deathTrail != deathFrame.visualEvents.end());
        CHECK(deathTrail->visualEffectId == KysChess::VFX_BEIMING);
        CHECK(deathTrail->sourceUnitId == 1);
        CHECK(deathTrail->targetUnitId == 2);
        CHECK(deathTrail->ultimateCast);
    }
}

TEST_CASE("Transmission picks a fresh living ally on paid casts and fills the healthiest ally on death",
    "[battle][core][transmission]")
{
    const auto rules = namedRules("[{類型: 北冥傳功, 每星傳功上限: 1}]", 710);
    for (const int star : {1, 2, 3})
    {
        CAPTURE(star);
        auto state = projectileBattle(500, 10);
        state.random = BattleRuntimeRandom(13u);
        state.units.require(1).star = star;
        state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = 777, .ownerUnitId = 1, .sourceTeam = 1}, rules);
        const auto release = [&](bool paid)
        {
            return dispatchEffects(state, {.ownerUnitId = 1}, EffectEvent::UltimateCommitted,
                CastEventData{.provenance = CoreDetail::plannedEffectCastProvenance(1, 777, true),
                    .targetUnitId = 0, .scheduledMpBarRelease = paid});
        };
        const auto solo = release(true);
        REQUIRE(solo.size() == 1);
        CHECK(solo.front().metadata.targetUnitId == 1);
        CHECK(release(false).empty());
        state.units.append({runtimeUnitSnapshot(2, 1, 90, {500, 100})});
        for (int i = 0; i <= star; ++i)
            applyEffects(state, release(true));
        state.units.append({runtimeUnitSnapshot(3, 1, 100, {550, 100})});
        state.units.append({runtimeUnitSnapshot(4, 1, 0, {600, 100})});
        state.units.require(3).vitals.maxHp = 500;
        CHECK(release(false).empty());
        bool selectedTwo{}, selectedThree{};
        for (int i = 0; i < 16; ++i)
        {
            const auto gift = release(true);
            REQUIRE(gift.size() == 1);
            const auto id = gift.front().metadata.targetUnitId;
            REQUIRE((id == 2 || id == 3));
            if (id == 3 && !selectedThree) applyEffects(state, gift);
            selectedTwo |= id == 2;
            selectedThree |= id == 3;
        }
        REQUIRE(selectedTwo);
        REQUIRE(selectedThree);
        const auto charges = [&](int id)
        {
            int total{};
            for (const auto& status : state.units.require(id).status.statuses)
                if (status.kind == BattleStatusKind::TransmittedPower) total += status.stacks;
            return total;
        };
        CHECK(charges(2) == star);
        CHECK(charges(3) == 1);
        REQUIRE(BattleStatusSystem::consume(state.units.require(2), BattleStatusKind::TransmittedPower));
        runBattleFrame(state);
        REQUIRE_FALSE(state.units.require(1).alive);
        CHECK(charges(2) == star - 1);
        CHECK(charges(3) == star);
    }
}

TEST_CASE("Beiming's death transfer belongs to the owner regardless of the killing shot",
    "[battle][core][transmission]")
{
    const auto rules = namedRules("[{類型: 北冥傳功, 每星傳功上限: 1}]");
    auto state = projectileBattle(500, 10000);
    state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = 777, .ownerUnitId = 0, .sourceTeam = 0}, rules);
    state.units.require(0).star = 2;
    SECTION("a reflected projectile kills the owner")
    {
        state.units.append({runtimeUnitSnapshot(2, 0, 100, {500, 100})});
        addTypedAttributeModifier(state, 1, BattleAttribute::ProjectileReflectChance, AttributeOperation::FlatAdd, 100);
        runBattleFrame(state);
        REQUIRE(state.pending.attacks.size() == 1);
        runBattleFrame(state);
        REQUIRE_FALSE(state.units.require(0).alive);
        const auto* gift = state.units.require(2).status.find(BattleStatusKind::TransmittedPower);
        REQUIRE(gift);
        CHECK(gift->stacks == 2);
    }
    SECTION("a borrower killed during windup cannot pass on the owner's death benefit")
    {
        state.units.append({runtimeUnitSnapshot(2, 1, 100, {500, 100})});
        auto& borrower = state.units.require(1);
        borrower.vitals.hp = 10;
        configureActionPlan(state, 1);
        auto pending = framePendingCastAction();
        pending.targetUnitId = 0;
        setTrackedPendingCast(state, 1, pending, true);
        borrower.animation.actFrame = 0;
        const auto castId = borrower.pendingCast->effectCast.provenance.castId;
        state.effectRules.bindBorrowedUltimateRules(castId, 1, 1, std::array{0});
        REQUIRE(state.effectRules.castScopedRuleCount(castId) > 0);
        runBattleFrame(state);
        REQUIRE_FALSE(borrower.alive);
        CHECK_FALSE(state.units.require(2).status.has(BattleStatusKind::TransmittedPower));
    }
}

TEST_CASE("Beiming returns one charge per full bar when the last teammate falls during windup",
    "[battle][core][transmission]")
{
    auto state = rangedDuel();
    state.units.append({runtimeUnitSnapshot(2, 0, 100, {400, 100})});
    state.units.require(1).vitals.hp = 10000;
    const auto& plan = configureActionPlan(state);
    auto& caster = state.units.require(0);
    caster.star = 3;
    state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = plan.ultimateSkill.id,
        .ownerUnitId = 0, .sourceTeam = 0}, namedRules("[{類型: 北冥傳功, 每星傳功上限: 1}]"));
    const auto charge = BattleStatusKind::TransmittedPower;
    for (int cycle = 0; cycle < 2; ++cycle)
    {
        caster.vitals.mp = caster.vitals.maxMp;
        caster.animation = {};
        runBattleFrame(state);
        REQUIRE(caster.pendingCast);
        CHECK_FALSE(caster.pendingCast->usesTransmittedPower);
        if (cycle == 0)
        {
            auto& teammate = state.units.require(2);
            teammate.alive = false;
            teammate.vitals.hp = 0;
        }
        caster.animation.actFrame = caster.pendingCast->castFrame;
        runToRelease(state);
        REQUIRE(caster.status.has(charge));
        CHECK(caster.status.find(charge)->stacks == 1);
        CHECK(caster.vitals.mp == 0);

        caster.animation = {};
        runBattleFrame(state);
        REQUIRE(caster.pendingCast);
        CHECK(caster.pendingCast->skillPlan.id == plan.ultimateSkill.id);
        CHECK(caster.pendingCast->usesTransmittedPower);
        caster.animation.actFrame = caster.pendingCast->castFrame;
        runToRelease(state);
        CHECK_FALSE(caster.status.has(charge));
    }
}

TEST_CASE("Transmission changes the next normal attack into the recipient's own free ultimate at release",
    "[battle][core][transmission]")
{
    auto state = rangedDuel();
    state.units.append({runtimeUnitSnapshot(2, 0, 100, {400, 100})});
    state.movement.frame = 1;
    const auto& plan = configureActionPlan(state);
    auto& caster = state.units.require(0);
    caster.animation = {};
    const auto charge = BattleStatusKind::TransmittedPower;
    seedStatusClock(caster.status, charge, 0);
    state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = plan.ultimateSkill.id,
        .ownerUnitId = 0, .sourceTeam = 0}, namedRules(
            "[{類型: 出招護盾, 每星護盾: 17}, {類型: 北冥傳功, 每星傳功上限: 1}]"));
    caster.star = 1;
    bool full{}, cancelled{}, refill{};
    SECTION("the ordinary cast preserves MP and activates the recipient's own effect") {}
    SECTION("a full bar takes priority and keeps the charge") { full = true; }
    SECTION("a cancelled windup leaves the charge unspent") { cancelled = true; }
    SECTION("MP gained during the windup stays with the recipient") { refill = true; }
    if (full) caster.vitals.mp = caster.vitals.maxMp;
    runBattleFrame(state);
    REQUIRE(caster.pendingCast);
    CHECK(caster.pendingCast->skillPlan.id == plan.ultimateSkill.id);
    CHECK(caster.pendingCast->effectCast.provenance.ultimate);
    CHECK(caster.status.has(charge));
    if (refill) caster.vitals.mp = caster.vitals.maxMp;
    const int mp = caster.vitals.mp;
    // Jump directly to release to isolate the MP payment from periodic regeneration.
    caster.animation.actFrame = caster.pendingCast->castFrame;
    if (cancelled)
    {
        auto& enemy = state.units.require(1);
        enemy.alive = false;
        enemy.vitals.hp = 0;
    }
    runToRelease(state);
    CHECK(caster.status.has(charge) == (full || cancelled));
    CHECK(caster.vitals.mp == (full ? 0 : mp));
    CHECK(caster.shield == (cancelled ? 0 : 17));
    // The free cast still grants its ordinary shield, but cannot transmit another free cast.
    CHECK(state.units.require(2).status.has(charge) == full);
}

TEST_CASE("Blink teleports at release and flanks follow the new facing", "[battle][core][runtime]")
{
    Pointf start{2304, 0};
    bool ranged{};
    SECTION("nearby enemy") {}
    SECTION("outside the battlefield") { start = {}; }
    SECTION("outside with flanking projectiles")
    {
        start = {};
        ranged = true;
    }
    auto state = testBattle({runtimeUnitSnapshot(0, 0, 100, start), runtimeUnitSnapshot(1, 1, 100, {2376, 72})});
    state.random = BattleRuntimeRandom(7u);
    addTestCastMobilityRule(state, 0, CastMobilityPolicy::BlinkAttack);
    auto& cast = configureActionPlan(state);
    if (ranged)
    {
        cast.normalSkill.form = BattleAttackForm::Ranged;
        ModifyAttackAction flanks;
        flanks.pattern = {.kind = AttackPatternKind::Flanks, .projectileCount = 2,
            .spreadDegrees = 60, .flankSpawnOffsetUnits = 40};
        flanks.addToBaseAttack = true;
        addTestOwnerRule(state, 0, 9300, 2, EffectEvent::AttackCommitted, flanks);
    }
    state.units.require(0).animation.cooldown = 0;

    runBattleFrame(state);

    const auto result = runToRelease(state);
    CHECK(result.blinkSoundCount == 1);
    const auto& moved = state.units.require(0);
    CHECK(moved.grid.x >= 0);
    CHECK(moved.grid.y >= 0);
    CHECK(moved.motion.position.x != start.x);
    CHECK(moved.motion.velocity.norm() == 0.0f);
    CHECK_FALSE(state.attacks.active.empty());
    if (ranged)
    {
        REQUIRE(state.attacks.active.size() == 3);
        const auto origin = state.units.require(0).motion.position;
        const auto& center = state.attacks.active.front().state;
        const auto facing = normalizedTo(center.velocity, 1.0, state.castConfig.minimumFacingNorm);
        const auto left = Pointf{-facing.y, facing.x};
        const auto forwardDistance = pointDistance(origin, center.travelOrigin);
        for (int i = 1; i <= 2; ++i)
        {
            CAPTURE(i);
            const auto& flank = state.attacks.active[i].state;
            const auto offset = flank.travelOrigin - origin;
            const auto direction = normalizedTo(flank.velocity, 1.0, state.castConfig.minimumFacingNorm);
            const int side = i == 1 ? -1 : 1;
            CHECK(offset.x * facing.x + offset.y * facing.y == Catch::Approx(forwardDistance * 0.8660254).margin(0.001));
            CHECK(offset.x * left.x + offset.y * left.y == Catch::Approx(side * (forwardDistance * 0.5 + 40)).margin(0.001));
            CHECK(direction.x * facing.x + direction.y * facing.y == Catch::Approx(0.8660254));
            CHECK(direction.x * left.x + direction.y * left.y == Catch::Approx(side * 0.5));
        }
    }
}

TEST_CASE("Returning blink converts only the opening ultimate into a ring",
    "[battle][core][blink][yue-sword]")
{
    const auto form = GENERATE(BattleAttackForm::Melee, BattleAttackForm::Ranged,
        BattleAttackForm::Chain, BattleAttackForm::Fan, BattleAttackForm::Ring);
    const Pointf start{2304, 720};
    auto state = testBattle({runtimeUnitSnapshot(0, 0, 1000, start),
        runtimeUnitSnapshot(1, 1, 10000, {2304, 2232}),
        runtimeUnitSnapshot(2, 1, 10000, {2304, 2376})});
    auto& plan = configureActionPlan(state);
    plan.ultimateSkill.form = form;
    auto& caster = state.units.require(0);
    caster.vitals.mp = caster.vitals.maxMp;
    caster.animation = {};
    state.movement.terrain.resize(64);
    for (auto& unit : state.units.all()) unit.stats.speed = 0;
    state.effectRules.append(testOwnerRuleBinding(state, 0, 52),
        namedRules("[{類型: 驚鴻一現, 返回幀數: 4}]"));
    runBattleFrame(state);
    REQUIRE(caster.pendingCast);
    const auto release = runToRelease(state);
    REQUIRE(hasVisualEvent(release, BattleVisualEventType::BlinkDeparture));
    REQUIRE(state.attacks.active.size() == 1);
    const auto& wave = state.attacks.active.front().state;
    CHECK(wave.attackForm == BattleAttackForm::Ring);
    CHECK(wave.skillId == plan.ultimateSkill.id);
    CHECK(wave.remainingBounces == 0);
    CHECK(wave.sharedMeleeSplashCount == 0);
    CHECK(wave.additionalHitStrengthPcts.empty());
    CHECK(pointDistance(wave.travelOrigin, caster.motion.position) < 1);
    for (int i = 0; i < 4; ++i) runBattleFrame(state);
    CHECK(pointDistance(caster.motion.position, start) < 1);
    caster.animation = {};
    caster.vitals.mp = caster.vitals.maxMp;
    state.units.setPosition(1, start + Pointf{90, 0}, state.gridTransform);
    runBattleFrame(state);
    REQUIRE(caster.pendingCast);
    CHECK(caster.pendingCast->skillPlan.form == form);
    CHECK_FALSE(hasVisualEvent(runToRelease(state), BattleVisualEventType::BlinkDeparture));
}

TEST_CASE("Returning blink keeps the original skill for delayed strikes, repeats and afterimages",
    "[battle][core][blink][yue-sword]")
{
    auto state = testBattle({runtimeUnitSnapshot(0, 0, 1000, {2304, 720}),
        runtimeUnitSnapshot(1, 1, 10000, {2304, 864}),
        runtimeUnitSnapshot(2, 1, 10000, {2304, 2196}),
        runtimeUnitSnapshot(3, 1, 10000, {2304, 2412})});
    state.movement.terrain.resize(64);
    for (auto& unit : state.units.all()) unit.stats.speed = 0;
    auto& skill = configureActionPlan(state).ultimateSkill;
    auto& caster = state.units.require(0);
    caster.operationCount = 1;
    caster.vitals.mp = caster.vitals.maxMp;
    caster.animation = {};
    state.effectRules.append(testOwnerRuleBinding(state, 0, 52),
        namedRules("[{類型: 驚鴻一現, 返回幀數: 4}]"));
    const EffectSourceBinding magic{.kind = EffectSourceKind::Magic, .sourceId = skill.id,
        .ownerUnitId = 0, .sourceTeam = 0};
    skill.form = GENERATE(BattleAttackForm::Melee, BattleAttackForm::Ranged);
    const int base = skill.form == BattleAttackForm::Melee ? state.castConfig.strengthenedMeleeStrengthPct : 100;
    const auto releaseOpening = [&](int expectedStrength) -> const BattleAttackInstance&
    {
        runBattleFrame(state);
        REQUIRE(caster.pendingCast);
        // The opening blink retargets from the isolated enemy to the distant pair.
        caster.pendingCast->targetUnitId = 1;
        runToRelease(state);
        REQUIRE(caster.usedReturnBlink);
        CHECK(caster.operationCount == 1);
        REQUIRE_FALSE(state.attacks.active.empty());
        const auto& wave = state.attacks.active.front();
        REQUIRE(wave.state.attackForm == BattleAttackForm::Ring);
        CHECK(wave.state.strengthPct == expectedStrength);
        const auto& context = state.effectIntegration.casts.at(wave.provenance.cast.castId);
        REQUIRE(wave.state.primaryTargetUnitId != 1);
        CHECK(context.originalTargetUnitId == wave.state.primaryTargetUnitId);
        CHECK(context.skill.form == skill.form);
        CHECK(context.operationType == skill.operation());
        return wave;
    };
    SECTION("the seven follow-ups keep their timing and original delivery")
    {
        state.effectRules.append(magic, namedRules(
            "[{類型: 延遲追加連擊, 追加次數: 7, 間隔幀數: 5, 傷害百分比: 18}]"));
        const auto& wave = releaseOpening(100);
        REQUIRE(state.pending.attacks.size() == 7);
        for (int i = 0; i < 7; ++i)
        {
            const auto& shot = state.pending.attacks[i];
            CHECK(shot.initial.attackForm == skill.form);
            CHECK(shot.initial.operationType == skill.operation());
            CHECK(shot.initial.primaryTargetUnitId == wave.state.primaryTargetUnitId);
            CHECK(shot.initial.strengthPct == base * 18 / 100);
            CHECK(shot.spawnDelayFrames == (i + 1) * 5 - 1);
            CHECK_FALSE(shot.provenance.rootAttack);
        }
    }
    SECTION("a free repeat uses the original operation")
    {
        state.effectRules.append(magic, namedRules("[{類型: 機率免費再出招, 機率百分比: 100}]"));
        releaseOpening(100);
        for (int i = 0; i < 180 && state.pending.attacks.empty(); ++i) runBattleFrame(state);
        REQUIRE(state.pending.attacks.size() == 1);
        const auto& child = state.pending.attacks.front();
        CHECK(child.provenance.cast.origin == CastOriginKind::FreeRepeat);
        CHECK(child.initial.attackForm == skill.form);
        CHECK(child.initial.operationType == skill.operation());
        CHECK(child.initial.strengthPct == base);
    }
    SECTION("the wave and its targeted afterimage keep cast modifiers")
    {
        ModifyAttackAction modifier;
        modifier.strengthPct = 60;
        modifier.projectileClearRadiusPct = 125;
        modifier.damageKind = BattleDamageKind::Pure;
        modifier.damageOverride = EffectNumber{.flat = 17};
        addTestOwnerRule(state, 0, 53, 2, EffectEvent::CastPlanned, modifier);
        state.effectRules.append(magic, namedRules(
            "[{類型: 出招殘影攻擊, 持續幀數: 90, 敵人數: 2, 殘影數: 1, 殘影傷害百分比: 40}]"));
        const auto& wave = releaseOpening(60);
        REQUIRE(state.attacks.active.size() == 2);
        const auto& echo = state.attacks.active.back();
        CHECK(echo.state.attackForm == skill.form);
        CHECK(echo.state.strengthPct == base * 60 / 100 * 40 / 100);
        for (const auto* hit : {&wave.state, &echo.state})
        {
            CHECK(hit->projectileClearRadiusPct == 125);
            CHECK(hit->damageKind == BattleDamageKind::Pure);
            CHECK(hit->payloadClass == BattleProjectilePayloadKind::ScriptedDamage);
            CHECK(hit->scriptedDamage == 17);
            REQUIRE(hit->scriptedDamageSource);
            CHECK(hit->scriptedDamageSource->sourceId == 53);
        }
        CHECK(echo.state.requirePreferredTarget);
        CHECK(echo.state.primaryTargetUnitId != wave.state.primaryTargetUnitId);
        CHECK(echo.state.primaryTargetUnitId != 1);
        CHECK(echo.provenance.parentAttackId == wave.provenance.attackId);
    }
}

TEST_CASE("Returning ring blink uses the densest landing once and keeps the wave at release",
    "[battle][core][blink][yue]")
{
    const Pointf start{2304, 720};
    auto state = testBattle({runtimeUnitSnapshot(0, 0, 1000, start),
        runtimeUnitSnapshot(1, 1, 10000, {2304, 1152}),
        runtimeUnitSnapshot(2, 1, 10000, {2304, 2232}),
        runtimeUnitSnapshot(3, 1, 10000, {2304, 2376})});
    auto& plan = configureActionPlan(state);
    plan.ultimateSkill.form = BattleAttackForm::Ring;
    plan.ultimateSkill.visualEffectId = VFX_YUE_SWORD;
    plan.ultimateSkill.projectileSpeedMultiplierPct = 220;
    state.castGeometry.projectileSpeed = 10.8;
    state.attacks.tagConfig.ring.ultimateRadiusUnits = 290;
    state.movement.terrain.resize(64);
    for (auto& unit : state.units.all()) unit.stats.speed = 0;
    auto& caster = state.units.require(0);
    caster.vitals.mp = caster.vitals.maxMp;
    caster.animation = {};
    const auto rules = namedRules("[{類型: 驚鴻一現, 返回幀數: 15}]");
    state.effectRules.append(testOwnerRuleBinding(state, 0, 52), rules);
    state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = plan.ultimateSkill.id,
        .ownerUnitId = 0, .sourceTeam = 0}, namedRules(
            "[{類型: 劍圈清除敵彈}, {類型: 機率命中使下次出招落空, 機率百分比: 100, 次數: 1}]"));
    addTestCastMobilityRule(state, 0, CastMobilityPolicy::DashAttack);
    bool occupied = false;
    bool noLanding = false;
    SECTION("normal return") {}
    SECTION("an enemy occupies the origin") { occupied = true; }
    SECTION("the weapon takes priority over regular blinks")
    {
        addTestCastMobilityRule(state, 0, CastMobilityPolicy::BlinkAttack);
    }
    SECTION("no cells near an enemy are walkable") { noLanding = true; }
    SECTION("no cell is available at release")
    {
        noLanding = true;
        occupied = true;
    }
    SECTION("automatic release leaves the opening unused")
    {
        caster.vitals.mp = 0;
        addTestPeriodicAutoUltimateRule(state, 0);
        const auto frame = runBattleFrame(state);
        REQUIRE_FALSE(state.pending.attacks.empty());
        CHECK_FALSE(caster.usedReturnBlink);
        CHECK_FALSE(caster.blinkReturn);
        CHECK_FALSE(hasVisualEvent(frame, BattleVisualEventType::BlinkDeparture));
        return;
    }
    runBattleFrame(state);
    REQUIRE(caster.pendingCast);
    CHECK_FALSE(caster.usedReturnBlink);
    CHECK(caster.pendingCast->skillPlan.travelPct == 100);
    if (noLanding)
    {
        state.movement.terrain.resize(64, false);
        if (!occupied)
        {
            state.movement.terrain.setWalkable(0, 0, true);
            state.movement.terrain.setWalkable(caster.grid.x, caster.grid.y, true);
        }
    }
    const auto release = runToRelease(state);
    if (noLanding)
    {
        CHECK_FALSE(caster.blinkReturn);
        CHECK_FALSE(caster.usedReturnBlink);
        CHECK(caster.slideRetreat);
        CHECK(caster.invincible == 0);
        CHECK_FALSE(hasVisualEvent(release, BattleVisualEventType::BlinkDeparture));
        CHECK(pointDistance(start, caster.motion.position) < 1);
        return;
    }
    REQUIRE(caster.blinkReturn);
    CHECK(caster.usedReturnBlink);
    CHECK_FALSE(caster.blinkTargetsWeakest);
    CHECK_FALSE(caster.slideRetreat);
    CHECK(caster.invincible == 15);
    CHECK(hasVisualEvent(release, BattleVisualEventType::BlinkDeparture));
    CHECK(pointDistance(caster.motion.position, {2304, 2304}) < 1);
    REQUIRE(state.attacks.active.size() == 1);
    const auto center = state.attacks.active.front().state.travelOrigin;
    CHECK(pointDistance(center, caster.motion.position) < 1);
    CHECK(state.attacks.active.front().state.totalFrame == 12);
    CHECK(state.attacks.active.front().state.projectileClearRadiusPct == 100);
    if (occupied) state.units.setPosition(1, start, state.gridTransform);
    int disarms = 0;
    for (int i = 1; i < 15; ++i)
    {
        const auto frame = runBattleFrame(state);
        disarms += static_cast<int>(std::ranges::count(frame.visualEvents, BattleVisualEventType::Disarm,
            &BattleVisualEvent::type));
        CHECK(pointDistance(caster.motion.position, center) < 1);
        CHECK(caster.invincible == 15 - i);
    }
    CHECK(disarms == 2);
    const auto returned = runBattleFrame(state);
    CHECK(hasVisualEvent(returned, BattleVisualEventType::BlinkReturn));
    CHECK_FALSE(caster.blinkReturn);
    CHECK(caster.invincible == 0);
    const auto distance = pointDistance(start, caster.motion.position);
    CHECK(distance == Catch::Approx(occupied ? std::sqrt(2.0) * SceneTileWidth : 0.0));
    caster.animation = {};
    caster.vitals.mp = caster.vitals.maxMp;
    state.units.setPosition(1, caster.motion.position + Pointf{90, 0}, state.gridTransform);
    runBattleFrame(state);
    REQUIRE(caster.pendingCast);
    CHECK(caster.pendingCast->skillPlan.travelPct == 100);
    const auto second = runToRelease(state);
    CHECK_FALSE(hasVisualEvent(second, BattleVisualEventType::BlinkDeparture));
    CHECK_FALSE(caster.blinkReturn);
}

TEST_CASE("Blink pursues the weakest vulnerable enemy on alternating casts", "[battle][core][blink]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {2304, 0}),
        runtimeUnitSnapshot(1, 1, 100, {2376, 72}),
        runtimeUnitSnapshot(2, 1, 100, {2448, 144}),
        runtimeUnitSnapshot(3, 1, 100, {2520, 216}),
    });
    auto& caster = state.units.require(0);
    configureActionPlan(state);
    addTestCastMobilityRule(state, 0, CastMobilityPolicy::BlinkAttack);
    caster.animation.cooldown = 0;
    caster.blinkTargetsWeakest = true;
    state.castConfig.blinkWeakTargetDefWeight = 4;
    state.units.require(1).stats.defence = 20;
    state.units.require(2).stats.defence = 10;
    state.units.require(3).invincible = 99;
    runBattleFrame(state);
    const auto frame = runToRelease(state);
    REQUIRE(frame.blinkSoundCount == 1);
    REQUIRE_FALSE(state.attacks.active.empty());
    CHECK(state.attacks.active.front().state.preferredTargetUnitId == 2);
    CHECK_FALSE(caster.blinkTargetsWeakest);
}

TEST_CASE("A ranged cast faces the nearest enemy and aims again at release", "[battle][core][cast]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}),
        runtimeUnitSnapshot(1, 1, 100, {360, 100}),
        runtimeUnitSnapshot(2, 1, 100, {180, 180}),
    });
    auto& caster = state.units.require(0);
    caster.style = CombatStyle::Ranged;
    caster.animation.cooldown = 0;
    configureActionPlan(state).normalSkill.form = BattleAttackForm::Ranged;
    SECTION("stun prevents windup")
    {
        KysChess::Battle::Test::seedStatusClock(caster.status, BattleStatusKind::Stun, 3);
        const auto frame = runBattleFrame(state);
        CHECK_FALSE(caster.pendingCast);
        CHECK_FALSE(caster.animation.acting());
        CHECK_FALSE(hasProjectilePresentationEvent(frame));
        return;
    }
    SECTION("aim is refreshed after windup")
    {
        const auto start = runBattleFrame(state);
        const auto& pending = caster.pendingCast;
        REQUIRE(pending);
        CHECK(pending->targetUnitId == 2);
        CHECK(pending->effectCast.provenance.magicId == 301);
        CHECK(caster.animation.operation == BattleOperationType::RangedProjectile);
        CHECK(caster.motion.facing.x > 0.6f);
        CHECK(caster.motion.facing.y > 0.6f);
        REQUIRE(start.gameplayEvents.size() == 1);
        CHECK(start.gameplayEvents.front().type == BattleGameplayEventType::CastStarted);
        REQUIRE(start.logEvents.size() == 1);
        CHECK(start.logEvents.front().targetUnitId == 2);
        CHECK(BattleLogTest::textOf(start.logEvents.front()) == "施放框架招式");
        CHECK_FALSE(hasProjectilePresentationEvent(start));

        state.units.setPosition(2, {220, 100}, state.gridTransform);
        const auto release = runToRelease(state);
        const auto* projectile = findVisualEvent(release, BattleVisualEventType::ProjectileSpawned, 0);
        REQUIRE(projectile);
        CHECK(projectile->position.x == caster.motion.position.x + 2 * SceneTileWidth);
        CHECK(projectile->position.y == caster.motion.position.y);
        CHECK(projectile->velocity.x > 0.0f);
        CHECK(projectile->velocity.y == Catch::Approx(0.0f).margin(0.001));
        REQUIRE(state.attacks.active.size() == 1);
        CHECK(state.attacks.active.front().state.additionalHitStrengthPcts.empty());
    }
}

TEST_CASE("Ranged conversion applies the selected range to movement, aim and projectile lifetime",
          "[battle][core][runtime]")
{
    struct Conversion
    {
        BattleAttackForm skill;
        int originalRange;
        int range;
        int speedPct;
        int reach;
        int flightFrames;
    };
    using enum BattleAttackForm;
    for (const auto& [form, original, range, speed, reach, flight] : {
        Conversion{Melee, 180, 288, 250, 306, 9},
        Conversion{Ranged, 432, 324, 300, 342, 9},
        Conversion{Chain, 432, 360, 200, 378, 15},
        Conversion{Ring, 180, 396, 150, 414, 22},
        Conversion{Melee, 180, 504, 500, 480, 8}})
    {
        CAPTURE(form, original, range);
        auto state = rangedDuel({260, 20}, {10, 20});
        auto& skill = configureActionPlan(state).normalSkill;
        skill.form = form;
        skill.travelUnits = original;
        state.effectRules.append(testOwnerRuleBinding(state, 0, 9300), namedRules(std::format(
            "[{{類型: 高速遠程攻擊, 彈速百分比: {}, 行程單位: {}}}]", speed, range)));
        auto& caster = state.units.require(0);
        caster.animation.cooldown = 0;
        const auto start = runBattleFrame(state);
        CHECK_FALSE(hasProjectilePresentationEvent(start));
        CHECK(caster.style == CombatStyle::Ranged);
        CHECK(caster.reach == Catch::Approx(reach));
        CHECK(caster.motion.position.x == 10);
        const auto& pending = caster.pendingCast;
        REQUIRE(pending);
        CHECK(caster.animation.operation == BattleOperationType::RangedProjectile);
        CHECK(pending->skillPlan.form == Ranged);
        CHECK(pending->skillPlan.travelUnits == range);
        runToRelease(state);
        REQUIRE(state.attacks.active.size() == 1);
        const auto& projectile = state.attacks.active.front().state;
        CHECK(projectile.attackForm == Ranged);
        CHECK(projectile.velocity.norm() == Catch::Approx(12.0 * speed / 100.0));
        CHECK(projectile.totalFrame == flight);
    }
}

TEST_CASE("Equipment fan waves keep the selected skill's range through cast commitment",
          "[battle][core][runtime][lore-equipment][fan-wave]")
{
    bool ultimate{};
    SECTION("normal attack") {}
    SECTION("ultimate") { ultimate = true; }

    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {10, 20}),
        runtimeUnitSnapshot(1, 1, 100, {260, 20}),
    });
    auto& cast = configureActionPlan(state);
    cast.normalSkill.travelUnits = 252;
    cast.ultimateSkill.travelUnits = 288;

    state.effectRules.append({.kind = EffectSourceKind::Equipment, .sourceId = 900, .ownerUnitId = 0, .sourceTeam = 0},
        namedRules("[{類型: 扇形氣浪, 彈速百分比: 250}]"));

    auto& caster = state.units.require(0);
    caster.vitals.mp = ultimate ? caster.vitals.maxMp : 20;
    caster.animation.cooldown = 0;
    runBattleFrame(state);
    const auto& pending = caster.pendingCast;
    REQUIRE(pending.has_value());
    CHECK(caster.animation.operation == BattleOperationType::RangedProjectile);
    CHECK(pending->skillPlan.form == BattleAttackForm::Fan);
    CHECK(pending->skillPlan.travelUnits == (ultimate ? 288 : 252));
    CHECK(pending->skillPlan.projectileSpeedMultiplierPct == 250);

    runToRelease(state);
    REQUIRE(state.attacks.active.size() == 1);
    const auto& attack = state.attacks.active.front().state;
    CHECK(attack.attackForm == BattleAttackForm::Fan);
    CHECK(attack.delivery == BattleAttackDelivery::Effect);
    CHECK(attack.velocity.norm() == Catch::Approx(30.0));
    CHECK(attack.totalFrame == (ultimate ? 14 : 8));
}

TEST_CASE("Melee blink and pursuit use their own settings independently of travel", "[battle][core][runtime]")
{
    auto state = rangedDuel({82, 20}, {10, 20});
    auto& skill = configureActionPlan(state).normalSkill;
    skill.form = BattleAttackForm::Melee;
    skill.travelUnits = 333;
    skill.melee = {.pursuitSpeed = 2.25, .blinkReachUnits = 169};
    auto& caster = state.units.require(0);
    caster.animation.cooldown = 0;
    caster.vitals.mp = 0;
    caster.operationCount = state.castConfig.strengthenedMeleeOperationCountThreshold;
    runBattleFrame(state);
    REQUIRE(caster.pendingCast);
    CHECK(caster.pendingCast->skillPlan.blinkReach == 169);
    runToRelease(state);
    REQUIRE(state.attacks.active.size() == 1);
    CHECK(state.attacks.active.front().state.velocity.norm() == Catch::Approx(2.25));
}

TEST_CASE("Melee normal conversion changes approach and attack delivery while preserving ultimates",
          "[battle][core][lore-equipment][unarmed-gloves]")
{
    bool ultimate{};
    float distance = 72.0f;
    SECTION("normal attack closes a ranged gap") { distance = 250.0f; }
    SECTION("normal attack uses melee delivery") {}
    SECTION("ultimate retains ranged delivery") { ultimate = true; }

    auto state = rangedDuel({2304 + distance, 720}, {2304, 720});
    auto& cast = configureActionPlan(state);
    cast.normalSkill.form = BattleAttackForm::Ranged;
    cast.normalSkill.travelUnits = 360;

    if (state.movement.terrain.empty()) state.movement.terrain.resize(BattleCoordCount);
    auto& caster = state.units.require(0);
    caster.vitals.mp = ultimate ? 100 : 20;
    caster.animation.cooldown = 0;
    state.effectRules.append({.kind = EffectSourceKind::Equipment, .sourceId = 900, .ownerUnitId = 0, .sourceTeam = 0},
        namedRules("[{類型: 普攻近戰化}]"));
    runBattleFrame(state);
    const auto& pending = caster.pendingCast;
    if (distance > 200.0f)
    {
        CHECK_FALSE(pending);
        CHECK(caster.motion.position.x > 2304.0f);
        return;
    }
    REQUIRE(pending.has_value());
    const auto operation = ultimate ? BattleOperationType::RangedProjectile : BattleOperationType::Melee;
    CHECK(caster.animation.operation == operation);
    runToRelease(state);
    REQUIRE_FALSE(state.attacks.active.empty());
    for (const auto& attack : state.attacks.active)
    {
        CHECK(attack.state.delivery == (ultimate
            ? BattleAttackDelivery::Projectile
            : BattleAttackDelivery::Contact));
    }
}

TEST_CASE("Transfer selects at commitment, even with no landing, and a borrowed one keeps the attack aim",
    "[battle][synergy][borrow]")
{
    auto state = testBattle({runtimeUnitSnapshot(0, 0, 100, {100,100}),
        runtimeUnitSnapshot(1, 1, 100, {200,100}), runtimeUnitSnapshot(2, 1, 50, {400,100})});
    auto& caster = state.units.require(0);
    caster.vitals = {25, 100, 100, 100};
    caster.star = 3;
    caster.animation.cooldown = 0;
    auto& ultimate = configureActionPlan(state).ultimateSkill;
    const auto bind = [&](int owner, int skill, const char* effects)
    {
        state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = skill, .ownerUnitId = owner,
            .sourceTeam = state.units.require(owner).team}, namedRules(effects));
    };
    int expectedTarget{};
    SECTION("native ring")
    {
        ultimate.id = 97;
        ultimate.form = BattleAttackForm::Ring;
        bind(0, 97, "[{類型: 乾坤救援}]");
        expectedTarget = 2;
    }
    SECTION("two opposing masters lend only one transfer")
    {
        ultimate.id = 43;
        bind(0, 43, "[{類型: 借用敵方絕招效果}]");
        bind(1, 97, "[{類型: 乾坤救援}]");
        bind(2, 97, "[{類型: 乾坤救援}]");
        expectedTarget = 1;
    }
    runBattleFrame(state);
    REQUIRE(caster.pendingCast);
    CHECK_FALSE(state.teamSynergies[0].rescued);
    CHECK_FALSE(state.teamSynergies[0].pulled);
    const auto frame = runToRelease(state);
    CHECK(caster.vitals.hp == 35);
    CHECK(caster.invincible == 10);
    CHECK(state.units.require(2).status.remainingFrames(BattleStatusKind::Stun) == 50);
    CHECK(state.teamSynergies[0].pulled);
    CHECK_FALSE(state.teamSynergies[1].pulled);
    CHECK(std::ranges::count_if(frame.logEvents, [](const auto& log) {
        return BattleLogTest::textOf(log) == "牽引";
    }) == 1);
    REQUIRE_FALSE(state.attacks.active.empty());
    CHECK(state.attacks.active.front().state.primaryTargetUnitId == expectedTarget);
}

TEST_CASE("Borrowed damage and shield share the caster's highest strike from before planning",
    "[battle][core][borrow]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 1000, {100, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 1, 1000, {300, 100}),
        runtimeUnitSnapshot(2, 1, 1000, {400, 100}),
    });
    auto& caster = state.units.require(0);
    caster.vitals = {1000, 1000, 100, 100};
    caster.star = 3;
    caster.animation.cooldown = 0;
    auto& ultimate = configureActionPlan(state).ultimateSkill;
    ultimate.id = 43;
    ultimate.travelUnits = 288;
    const auto bind = [&](int owner, int skill, const char* effects) {
        state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = skill,
            .ownerUnitId = owner, .sourceTeam = state.units.require(owner).team}, namedRules(effects));
    };
    bind(0, 43, "[{類型: 借用敵方絕招效果}]");
    bind(1, 16, "[{類型: 承傷蓄力加傷, 傷害轉換百分比: 50}]");
    bind(2, 36, "[{類型: 承傷蓄力護盾, 護盾轉換百分比: 25}]");
    const auto receive = [&](int amount, BattleDamageKind kind, bool direct = true) {
        BattleDamageSystem::apply(state, {.attackerUnitId = 1, .defenderUnitId = 0,
            .baseDamage = amount, .damageKind = kind}, {.directAttack = direct});
    };
    caster.setShield(20);
    receive(100, BattleDamageKind::Skill);
    receive(120, BattleDamageKind::Pure);
    receive(150, BattleDamageKind::Skill, false);
    runBattleFrame(state);
    REQUIRE(caster.pendingCast);
    receive(40, BattleDamageKind::Physical);
    runToRelease(state);
    CHECK(caster.shield == 20);
    CHECK(caster.damage.highestHitSinceLastUltimate == 0);

    receive(140, BattleDamageKind::Physical);
    int bonus{};
    for (int frame = 0; frame < 30 && !bonus; ++frame)
    {
        const auto result = runBattleFrame(state);
        for (const auto& log : result.logEvents)
            if (log.type == BattleLogEventType::Damage && log.damageKind == BattleDamageKind::Pure
                && log.sourceUnitId == 0)
                bonus += log.amount;
    }
    CHECK(bonus == 40);
    CHECK(caster.damage.highestHitSinceLastUltimate == 120);
}

TEST_CASE("Borrowed rules follow the planned cast through release",
          "[battle][core][runtime][borrow][exact-runtime]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {10, 20}),
        runtimeUnitSnapshot(1, 1, 100, {260, 20}),
    });

    auto& cast = configureActionPlan(state);
    cast.ultimateSkill.id = 43;
    cast.ultimateSkill.form = BattleAttackForm::Melee;
    cast.ultimateSkill.travelUnits = 180;

    auto& caster = state.units.require(0);
    caster.animation.cooldown = 0;
    caster.vitals.mp = 100;
    caster.vitals.maxMp = 100;

    state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = 43, .ownerUnitId = 0, .sourceTeam = 0},
        namedRules("[{類型: 借用敵方絕招效果}]"));
    state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = 18, .ownerUnitId = 1, .sourceTeam = 1},
        namedRules("[{類型: 武功遠程化}]"));

    const auto plannedFrame = runBattleFrame(state);
    const auto& pending = caster.pendingCast;
    REQUIRE(pending.has_value());
    const auto castId = pending->effectCast.provenance.castId;
    CHECK(pending->effectCast.provenance.magicId == 43);
    CHECK(pending->effectCast.provenance.ultimate);
    CHECK(caster.animation.operation == BattleOperationType::RangedProjectile);
    CHECK(pending->skillPlan.form == BattleAttackForm::Ranged);
    CHECK(state.effectRules.castScopedRuleCount(castId) == 1);
    CHECK_FALSE(hasProjectilePresentationEvent(plannedFrame));

    const auto committedFrame = runToRelease(state);
    CHECK(hasProjectilePresentationEvent(committedFrame));
    REQUIRE_FALSE(state.attacks.active.empty());
    const auto& attack = state.attacks.active.front();
    CHECK(attack.state.operationType == BattleOperationType::RangedProjectile);
    CHECK(attack.provenance.cast.castId == castId);
    CHECK(attack.state.totalFrame == 30);
    CHECK(attack.provenance.cast.magicId == 43);
    CHECK(state.effectRules.castScopedRuleCount(castId) == 1);
}

TEST_CASE("Ring casters approach beyond projectile range and stop outside melee", "[battle][core][runtime]")
{
    float gap = 260;
    SECTION("Approach from within ordinary projectile reach") {}
    SECTION("Cast one tile beyond melee") { gap = 130; }
    BattleRuntimeState state;
    configureRuntimeMovement(state, worldWith({
        unit(0, 0, {10, 20, 0}), unit(1, 1, {10 + gap, 20, 0}),
    }));
    state.attacks = attackWorld();
    auto& cast = configureActionPlan(state);
    state.movement.config.meleeAttackReach = 99;
    state.movement.config.meleeLocalTargetRadius = 276;
    cast.normalSkill.form = BattleAttackForm::Ring;
    cast.normalSkill.travelUnits = 360;
    state.units.require(0).animation.cooldown = 0;

    runBattleFrame(state);

    const auto& caster = state.units.require(0);
    CHECK(caster.style == CombatStyle::Ranged);
    CHECK(caster.reach == 135);
    CHECK((caster.pendingCast.has_value()) == (gap <= 135));
}

TEST_CASE("BattleFrameRunner_FastRangedAdvancesWhenOutsideExplicitRange", "[battle][core][runtime]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {2304, 720}),
        runtimeUnitSnapshot(1, 1, 100, {2714, 720}),
    });
    auto& cast = configureActionPlan(state);
    cast.normalSkill.form = BattleAttackForm::Ranged;
    cast.normalSkill.travelUnits = 432;
    if (state.movement.terrain.empty()) state.movement.terrain.resize(BattleCoordCount);
    state.units.require(0).animation.cooldown = 0;
    state.effectRules.append(testOwnerRuleBinding(state, 0, 9300),
        namedRules("[{類型: 高速遠程攻擊, 彈速百分比: 300, 行程單位: 324}]"));

    runBattleFrame(state);

    CHECK(state.units.require(0).reach == Catch::Approx(342.0));
    CHECK(state.units.require(0).motion.position.x > 2304.0f);
    CHECK_FALSE(state.units.require(0).pendingCast);
}

TEST_CASE("BattleFrameRunner_AreaSkillUsesHeavyReachForMovementAndCast", "[battle][core][runtime]")
{
    auto state = rangedDuel({152, 20}, {10, 20});
    auto& cast = configureActionPlan(state);
    cast.ultimateSkill.form = BattleAttackForm::Ranged;
    cast.ultimateSkill.travelUnits = 180;
    auto& caster = state.units.require(0);
    caster.animation.cooldown = 0;
    caster.vitals.mp = caster.vitals.maxMp;

    runBattleFrame(state);

    CHECK(caster.style == CombatStyle::Ranged);
    CHECK(caster.reach == Catch::Approx(198.0));
    CHECK(caster.motion.position.x == Catch::Approx(10.0));
    CHECK(caster.motion.position.y == Catch::Approx(20.0));
    auto& pending = caster.pendingCast;
    REQUIRE(pending.has_value());
    CHECK(caster.animation.operation == BattleOperationType::RangedProjectile);
    CHECK(pending->skillPlan.reach == Catch::Approx(198.0));
    CHECK(pending->skillPlan.blinkReach == Catch::Approx(242.0));
}

TEST_CASE("A heavy ranged ultimate keeps all contact hits on one straight projectile", "[battle][core][runtime]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 1, 100, {220, 100}),
        runtimeUnitSnapshot(2, 1, 100, {220, 140}),
        runtimeUnitSnapshot(3, 1, 100, {220, 90}),
    });
    auto& caster = state.units.require(0);
    caster.animation.cooldown = 0;
    caster.vitals.mp = caster.vitals.maxMp;
    state.units.require(3).alive = false;
    configureActionPlan(state).ultimateSkill.travelUnits = 288;

    CHECK_FALSE(hasProjectilePresentationEvent(runBattleFrame(state)));
    const auto release = runToRelease(state);
    const auto spawn = BattleVisualEventType::ProjectileSpawned;
    REQUIRE(std::ranges::count(release.visualEvents, spawn, &BattleVisualEvent::type) == 1);
    CHECK(findVisualEvent(release, spawn)->targetUnitId == -1);
    REQUIRE(state.attacks.active.size() == 1);
    const auto& projectile = state.attacks.active.front().state;
    CHECK_FALSE(projectile.track);
    CHECK(projectile.additionalHitStrengthPcts == std::vector<int>{35, 35, 35});
}

TEST_CASE("Sliding enters before windup and leaves after one ordinary release", "[battle][core][runtime]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {2304, 2304}),
        runtimeUnitSnapshot(1, 1, 100, {2529, 2304}),
    });
    auto& caster = state.units.require(0);
    caster.animation = {};
    state.units.require(1).stats.speed = 0;
    caster.stats.speed = 120;
    addTestCastMobilityRule(state, 0, CastMobilityPolicy::DashAttack);
    auto& skill = configureActionPlan(state).normalSkill;
    SECTION("melee") { skill.form = BattleAttackForm::Melee; }
    SECTION("ring") { skill.form = BattleAttackForm::Ring; }
    state.movement.terrain.resize(64);
    state.movement.config.maxDashDistance = 180;
    state.movement.config.dashCooldownFrames = 5;
    runBattleFrame(state);
    CHECK_FALSE(caster.pendingCast);
    REQUIRE(caster.motion.movementDashFrames > 0);
    for (int step = 0; step < 20 && !caster.pendingCast; ++step) runBattleFrame(state);
    REQUIRE(caster.pendingCast);
    CHECK(caster.animation.operation == skill.operation());
    runToRelease(state);
    CHECK(caster.slideRetreat.has_value());
    CHECK(caster.motion.actionDashFrames == 0);
    runBattleFrame(state);
    CHECK_FALSE(caster.slideRetreat);
    CHECK(caster.motion.movementDashFrames > 0);
}

TEST_CASE("Ranged Ta Xue releases before sliding sideways and can fire again on cooldown",
    "[battle][core][runtime][movement][taxue]")
{
    const Pointf start{2304, 1080};
    auto state = rangedDuel({2574, 1080}, start);
    state.movement.terrain.resize(BattleCoordCount);
    auto& caster = state.units.require(0);
    auto& target = state.units.require(1);
    caster.stats.speed = 120;
    caster.animation = {};
    target.stats.speed = 0;
    target.vitals.hp = target.vitals.maxHp = 1000;
    addTestCastMobilityRule(state, 0, CastMobilityPolicy::DashAttack);
    auto& skill = configureActionPlan(state).normalSkill;
    skill.form = GENERATE(BattleAttackForm::Ranged, BattleAttackForm::Fan, BattleAttackForm::Chain);
    skill.travelUnits = 288;
    state.attacks.waveTargetRadius = state.movement.config.bodyRadius;

    runBattleFrame(state);
    runToRelease(state);
    REQUIRE(caster.slideRetreat);
    CHECK(pointDistance(caster.motion.position, start) == 0);
    runBattleFrame(state);
    REQUIRE_FALSE(caster.slideRetreat);
    REQUIRE(caster.motion.movementDashFrames == state.movement.config.dashFrames);
    for (int i = 0; i < state.movement.config.dashFrames; ++i) runBattleFrame(state);
    const auto step = caster.motion.position - start;
    CHECK(std::abs(step.y) > std::abs(step.x));
    CHECK(pointDistance(caster.motion.position, target.motion.position) <= caster.reach);
    const int remaining = caster.animation.cooldown;
    for (int i = 0; i < remaining; ++i) runBattleFrame(state);
    CHECK(target.vitals.hp < target.vitals.maxHp);
    REQUIRE(caster.pendingCast);
    CHECK(caster.pendingCast->targetUnitId == target.id);
}

TEST_CASE("Ranged attacks clear dash spread and release a projectile without dash hits", "[battle][core][runtime]")
{
    auto state = rangedDuel({180, 100});
    auto& caster = state.units.require(0);
    caster.stats.speed = 180;
    caster.motion.movementDashSpreadFrames = 9;
    caster.animation.cooldown = 0;
    addTestCastMobilityRule(state, 0, CastMobilityPolicy::DashAttack);
    configureActionPlan(state).normalSkill.form = BattleAttackForm::Ranged;

    CHECK_FALSE(hasProjectilePresentationEvent(runBattleFrame(state)));
    REQUIRE(caster.pendingCast);
    CHECK(caster.animation.operation == BattleOperationType::RangedProjectile);
    CHECK(caster.motion.movementDashSpreadFrames == 0);

    const auto release = runToRelease(state);
    CHECK(hasVisualEvent(release, BattleVisualEventType::ProjectileSpawned));
    REQUIRE(state.attacks.active.size() == 1);
    CHECK(state.attacks.active.front().state.operationType == BattleOperationType::RangedProjectile);
}

TEST_CASE("BattleFrameRunner_PostDashRetreatYieldsMovementPlannerToPhysics", "[battle][core][runtime]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}),
        runtimeUnitSnapshot(1, 1, 100, {210, 100}),
    });
    state.movement.config.gravity = 0.0f;
    state.movement.config.friction = 0.0f;
    state.movement.config.postDashSpreadFrames = 6;
    state.movement.config.tileWidth = 100.0;
    state.movement.config.bodyRadius = SceneTileWidth;
    state.movement.terrain.resize(2);
    auto& motion = state.units.require(0).motion;
    motion.postDashRetreatVelocity = { -5, 0, 0 };
    motion.postDashRetreatFrames = 2;

    runBattleFrame(state);

    CHECK(motion.position.x == Catch::Approx(95.0f));
    CHECK(motion.velocity.x == Catch::Approx(-5.0f));
    CHECK(motion.postDashRetreatFrames == 1);
}

TEST_CASE("BattleFrameRunner_CastStartJittersPendingReleaseFrame", "[battle][core][runtime]")
{
    auto state = rangedDuel();
    state.random = BattleRuntimeRandom(2u);

    auto& cast = configureActionPlan(state);
    cast.normalSkill.form = BattleAttackForm::Ranged;

    state.units.require(0).animation.cooldown = 0;

    BattleRuntimeRandom expectedRandom(2u);
    const int baseCastFrame = state.castConfig.castFrames[battleOperationIndex(BattleOperationType::RangedProjectile)];
    const int expectedReleaseFrame = baseCastFrame + expectedRandom.nextInt(3) - 1;
    REQUIRE(expectedReleaseFrame != baseCastFrame);

    runBattleFrame(state);

    auto& pending = state.units.require(0).pendingCast;
    REQUIRE(pending.has_value());
    CHECK(pending->castFrame == expectedReleaseFrame);

    auto& caster = state.units.require(0);
    caster.animation.actFrame = expectedReleaseFrame - 1;
    auto early = runBattleFrame(state);
    CHECK_FALSE(hasProjectilePresentationEvent(early));
    REQUIRE(caster.pendingCast.has_value());

    auto release = runBattleFrame(state);
    CHECK(hasVisualEvent(release, BattleVisualEventType::ProjectileSpawned));
    CHECK_FALSE(caster.pendingCast);
}

TEST_CASE("BattleFrameRunner_DualWieldUltimateRetainsCastIdentityWhileSuppressingAttackRules", "[battle][core][runtime][lifecycle]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 1, 100, {220, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(2, 1, 100, {220, 150}, CombatStyle::Ranged),
    });

    auto& cast = configureActionPlan(state);
    cast.normalSkill.form = BattleAttackForm::Ranged;
    state.attacks.tagConfig.ranged.ultimateFollowUp = {3, 32};

    ModifyAttackAction dualWield;
    dualWield.runtimeBehavior = DelayedAlternateAttackBehavior{
        .delayFrames = 6,
        .damagePct = 45,
        .attackerBlockGainChancePct = 50,
    };
    addTestOwnerRule(
        state,
        0,
        9400,
        1,
        EffectEvent::AttackCommitted,
        dualWield);
    auto& caster = state.units.require(0);
    caster.shield = 30;
    caster.animation.cooldown = 0;
    caster.vitals.mp = caster.vitals.maxMp;

    runBattleFrame(state);
    const auto& pending = caster.pendingCast;
    REQUIRE(pending);
    REQUIRE(pending->effectCast.provenance.ultimate);
    const auto release = runToRelease(state);

    CHECK(caster.shield == 30);
    const auto followUp = std::ranges::find_if(
        state.pending.attacks,
        [](const BattleAttackSpawnRequest& request)
        {
            return request.initial.castSubrequestKind == BattleAttackCastSubrequestKind::DualWieldFollowUp;
        });
    REQUIRE(followUp != state.pending.attacks.end());
    CHECK(followUp->initial.strengthPct == 45);
    CHECK(followUp->initial.additionalHitStrengthPcts == std::vector<int>{14, 14, 14});
    CHECK(followUp->spawnDelayFrames == 5);
    CHECK(followUp->attackerDualWieldBlockGainChancePct == 50);
    CHECK(followUp->initial.preferredTargetUnitId == 2);
    CHECK(followUp->provenance.cast.ultimate);
    CHECK(followUp->provenance.cast.origin == CastOriginKind::Ultimate);
    CHECK(followUp->provenance.cast.propagation == CastPropagationPolicy::SourceRules);
    CHECK(followUp->provenance.propagation
          == CastPropagationPolicy::SuppressUltimateRules);
    CHECK(followUp->provenance.origin == BattleAttackOriginKind::FollowUp);
    CHECK_FALSE(followUp->provenance.rootAttack);
    CHECK_FALSE(followUp->provenance.mainHit);
    CHECK_FALSE(std::ranges::any_of(release.logEvents, [](const BattleLogEvent& event)
        {
            return event.resourceId == BattleResourceSemanticId::Shield;
        }));
}

TEST_CASE("A second enemy is targeted when the first dies during windup", "[battle][core][cast]")
{
    auto state = rangedDuel();
    state.movement.frame = 1; // Skip the opening MP regeneration pulse.
    state.units.append({runtimeUnitSnapshot(2, 1, 100, {220, 220})});
    configureActionPlan(state);
    setTrackedPendingCast(state, 0);
    auto& target = state.units.require(1);
    target.alive = false;
    target.vitals.hp = 0;

    const auto result = runBattleFrame(state);
    CHECK(state.units.pendingCastCount() == 0);
    CHECK(state.units.require(0).vitals.mp == 25);
    const auto* spawn = findVisualEvent(result, BattleVisualEventType::ProjectileSpawned, 0);
    REQUIRE(spawn);
    CHECK(spawn->velocity.x > 0.0f);
    CHECK(spawn->velocity.y > 0.0f);
}

TEST_CASE("Losing the caster or the last target during windup releases borrowed rules", "[battle][core][cast]")
{
    auto state = rangedDuel();
    state.movement.frame = 1; // Skip the opening MP regeneration pulse.
    configureActionPlan(state);
    auto& caster = state.units.require(0);
    caster.operationCount = 1;
    caster.damage.highestHitSinceLastUltimate = 83;
    state.effectRules.append({ .kind = EffectSourceKind::Magic, .sourceId = 18, .ownerUnitId = 1, .sourceTeam = 1 },
        namedRules("[{類型: 命中眩暈, 持續幀數: 10}]"));
    setTrackedPendingCast(state, 0);
    const auto castId = caster.pendingCast->effectCast.provenance.castId;
    state.effectRules.bindBorrowedUltimateRules(castId, 0, 0, std::array{1});
    REQUIRE(state.effectRules.castScopedRuleCount(castId) == 1);
    int dead{};
    SECTION("caster died") { dead = 0; }
    SECTION("last enemy died") { dead = 1; }
    auto& lost = state.units.require(dead);
    lost.alive = false;
    lost.vitals.hp = 0;

    const auto frame = runBattleFrame(state);
    CHECK(state.units.pendingCastCount() == 0);
    CHECK(caster.operationCount == 1);
    CHECK(caster.damage.highestHitSinceLastUltimate == 83);
    CHECK(caster.vitals.mp == 20);
    CHECK_FALSE(caster.animation.acting());
    CHECK(caster.animation.actType == -1);
    CHECK_FALSE(hasProjectilePresentationEvent(frame));
    CHECK(state.effectRules.castScopedRuleCount(castId) == 0);
    CHECK(state.castLifecycle.activeCastIds().empty());
    CHECK(state.castLifecycle.work().empty());
}

TEST_CASE("BattleFrameRunner_CommitsTypedResourceEffectsOnActionCommit", "[battle][core][runtime]")
{
    auto state = rangedDuel();
    auto& unit = state.units.require(0);
    unit.vitals.mp = 5;
    unit.vitals.maxMp = 50;

    ChangeResourceAction restoreMp;
    restoreMp.resource = BattleResource::Mp;
    restoreMp.amount.flat = 8;
    restoreMp.kind = ResourceChangeKind::Restore;
    ChangeResourceAction grantShield;
    grantShield.resource = BattleResource::Shield;
    grantShield.amount.flat = 12;
    grantShield.kind = ResourceChangeKind::Grant;
    ChangeResourceAction grantInvincibility;
    grantInvincibility.resource = BattleResource::InvincibilityFrames;
    grantInvincibility.amount.flat = 12;
    grantInvincibility.kind = ResourceChangeKind::Grant;
    EffectRule committedResources;
    committedResources.id = { 1 };
    committedResources.event = EffectEvent::AttackCommitted;
    committedResources.selector.kind = EffectSelectorKind::Self;
    committedResources.actions = {
        { restoreMp },
        { grantShield },
        { grantInvincibility },
    };
    const auto binding = testOwnerRuleBinding(state, 0, 9600);
    state.effectRules.append(binding, committedResources);

    configureActionPlan(state);
    setTrackedPendingCast(state, 0);

    auto result = runBattleFrame(state);

    CHECK(state.units.pendingCastCount() == 0);
    CHECK(unit.vitals.mp == 19);
    CHECK(unit.shield == 12);
    CHECK(unit.invincible == 12);
    CHECK(state.effectRules.activationCount(binding, { 1 }) == 1);
    CHECK_FALSE(result.logEvents.empty());
}

TEST_CASE("BattleFrameRunner_TypedSpiralBleedCarriesCastLineageAndWork", "[battle][core][runtime][magic]")
{
    auto state = rangedDuel();
    auto& unit = state.units.require(0);
    unit.star = 3;
    const auto spiralBinding = testOwnerRuleBinding(state, 0, 301);
    addTestOwnerRule(state, 0, 301, 1, EffectEvent::AttackCommitted,
        ModifyAttackAction{{.runtimeBehavior = ExpandingSpiralAttackBehavior{
            .projectileCount = 1, .bleedStacks = 2, .baseFrames = 20, .framesPerStar = 15}}});

    auto& cast = configureActionPlan(state);
    auto pending = framePendingCastAction();
    pending.skillPlan.id = 301;
    bool ultimate = true;
    SECTION("ultimate projectile") {}
    SECTION("fitting a normal ring to whole frames preserves spiral growth")
    {
        ultimate = false;
        state.castGeometry.projectileSpeed = 10;
        state.attacks.tagConfig.ring.normalRadiusUnits = 82;
        cast.normalSkill.form = BattleAttackForm::Ring;
        pending.skillPlan = cast.normalSkill;
    }
    setTrackedPendingCast(state, 0, std::move(pending), ultimate);

    runBattleFrame(state);

    const auto& attacks = state.attacks.active;
    const auto spiralIt = std::find_if(
        attacks.begin(),
        attacks.end(),
        [](const BattleAttackInstance& attack)
        {
            return attack.state.scriptedBleedStacks == 2;
    });
    REQUIRE(spiralIt != attacks.end());
    REQUIRE(spiralIt->spiral);
    CHECK(spiralIt->spiral->radiusGrowth == Catch::Approx(state.castGeometry.projectileSpeed * 0.9));
    if (!ultimate)
    {
        const auto wave = std::ranges::find_if(attacks, [](const BattleAttackInstance& attack)
        {
            return attack.state.attackForm == BattleAttackForm::Ring;
        });
        REQUIRE(wave != attacks.end());
        CHECK(wave->state.velocity.norm() == Catch::Approx(10.25));
    }
    REQUIRE(spiralIt->provenance.valid());
    CHECK(spiralIt->provenance.cast.magicId == 301);
    CHECK_FALSE(spiralIt->provenance.rootAttack);
    CHECK(spiralIt->provenance.origin == BattleAttackOriginKind::CastDerived);
    CHECK(spiralIt->provenance.propagation == CastPropagationPolicy::SourceHitRulesOnly);
    CHECK(spiralIt->provenance.sharedHitGroupId > 0);
    CHECK(spiralIt->castWork.valid());
    CHECK(spiralIt->state.totalFrame == 65);
    CHECK(state.effectRules.activationCount(spiralBinding, { 1 }) == 1);

    for (int frame = 0;
         frame < 40
            && !state.units.require(1).status.has(BattleStatusKind::Bleed);
         ++frame)
    {
        runBattleFrame(state);
    }

    const auto* bleed = state.units.require(1).status.find(
        BattleStatusKind::Bleed);
    REQUIRE(bleed);
    CHECK(bleed->source.binding == spiralBinding);
    CHECK(bleed->source.ruleId == EffectRuleId{1});

    // A configured application joins the same bleed group as the spiral blades.
    const auto ceiling = *bleed->stackLimit + 2;
    const int layers = bleed->stacks;
    const EffectSourceBinding equipment{
        .kind = EffectSourceKind::Equipment, .sourceId = 9901, .ownerUnitId = 0, .sourceTeam = 0};
    BattleStatusSystem::apply(state.units.require(1), {
        .status = BattleStatusKind::Bleed, .stack = EffectStackPolicy::AddStack, .stackLimit = ceiling,
        .behavior = catalogStatusBehavior(BattleStatusKind::Bleed)}, {equipment, EffectRuleId{9901}});
    const auto* joined = state.units.require(1).status.find(BattleStatusKind::Bleed);
    REQUIRE(joined);
    CHECK(joined->stacks == layers + 1);
    CHECK(joined->stackLimit == ceiling);
    CHECK(joined->source.binding == equipment);
}

TEST_CASE("BattleFrameRunner_EnemyMpDamageAllTriggersOnceOnActionCommit", "[battle][core][runtime]")
{
    auto makeState = []()
    {
        auto state = testBattle({
            runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
            runtimeUnitSnapshot(1, 1, 100, {220, 100}),
            runtimeUnitSnapshot(2, 1, 100, {240, 200}),
            runtimeUnitSnapshot(3, 0, 100, {120, 100}),
        });
        state.units.require(0).vitals.mp = 30;
        state.units.require(1).vitals.mp = 25;
        state.units.require(2).vitals.mp = 6;
        state.units.require(3).vitals.mp = 40;

        configureActionPlan(state);
        setTrackedPendingCast(state, 0);
        return state;
    };

    auto baseline = makeState();
    runBattleFrame(baseline);

    auto state = makeState();
    ChangeResourceAction drainMp;
    drainMp.resource = BattleResource::Mp;
    drainMp.amount.flat = 10;
    drainMp.kind = ResourceChangeKind::Remove;
    EffectRule drainEnemies;
    drainEnemies.id = { 1 };
    drainEnemies.event = EffectEvent::AttackCommitted;
    drainEnemies.selector.kind = EffectSelectorKind::Enemies;
    drainEnemies.actions = { { drainMp } };
    const auto binding = testOwnerRuleBinding(state, 0, 9601);
    state.effectRules.append(binding, drainEnemies);

    auto result = runBattleFrame(state);

    CHECK(state.units.require(0).vitals.mp == baseline.units.require(0).vitals.mp);
    CHECK(state.units.require(1).vitals.mp == baseline.units.require(1).vitals.mp - 10);
    CHECK(state.units.require(2).vitals.mp == 0);
    CHECK(state.units.require(3).vitals.mp == baseline.units.require(3).vitals.mp);
    CHECK(state.effectRules.activationCount(binding, { 1 }) == 1);
    CHECK_FALSE(result.logEvents.empty());
}

TEST_CASE("BattleFrameRunner_AppliesCastScopedMpRestoreAfterUltimateSpend", "[battle][core][runtime]")
{
    auto state = rangedDuel();

    auto& unit = state.units.require(0);
    unit.vitals.mp = 100;
    unit.vitals.maxMp = 100;

    ChangeResourceAction restoreMp;
    restoreMp.resource = BattleResource::Mp;
    restoreMp.amount.flat = 8;
    restoreMp.kind = ResourceChangeKind::Restore;
    EffectRule restoreAfterUltimate;
    restoreAfterUltimate.id = { 1 };
    restoreAfterUltimate.event = EffectEvent::UltimateCommitted;
    restoreAfterUltimate.selector.kind = EffectSelectorKind::Self;
    restoreAfterUltimate.actions = { { restoreMp } };
    const auto binding = testOwnerRuleBinding(state, 0, 9602);
    state.effectRules.append(binding, restoreAfterUltimate);

    auto& cast = configureActionPlan(state);
    cast.normalSkill.id = 101;
    auto action = framePendingCastAction();
    setTrackedPendingCast(state, 0, std::move(action), true);

    runBattleFrame(state);

    CHECK(state.units.pendingCastCount() == 0);
    CHECK(unit.vitals.mp == 8);
    CHECK(state.effectRules.activationCount(binding, { 1 }) == 1);
}

TEST_CASE("BattleFrameRunner_CastScopedMpRestoreDoesNotChangeLaterSameFrameCastSelection", "[battle][core][runtime]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 0, 100, {120, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(2, 1, 100, {220, 100}),
    });

    state.units.require(0).vitals.mp = 5;
    state.units.require(0).vitals.maxMp = 100;
    state.units.require(1).animation.cooldown = 0;
    state.units.require(1).vitals.mp = 90;
    state.units.require(1).vitals.maxMp = 100;

    ChangeResourceAction restoreMp;
    restoreMp.resource = BattleResource::Mp;
    restoreMp.amount.flat = 10;
    restoreMp.kind = ResourceChangeKind::Restore;
    EffectRule restoreTeam;
    restoreTeam.id = { 1 };
    restoreTeam.event = EffectEvent::AttackCommitted;
    restoreTeam.selector.kind = EffectSelectorKind::Allies;
    restoreTeam.actions = { { restoreMp } };
    state.effectRules.append(testOwnerRuleBinding(state, 0, 9603), restoreTeam);

    configureActionPlan(state);
    configureActionPlan(state, 1);
    setTrackedPendingCast(state, 0);

    runBattleFrame(state);

    const auto& pending = state.units.require(1).pendingCast;
    REQUIRE(pending.has_value());
    CHECK_FALSE(pending->effectCast.provenance.ultimate);
    CHECK(pending->effectCast.provenance.magicId == 301);
    CHECK(state.units.require(1).vitals.mp == 100);
}

TEST_CASE("Release emits one projectile and sound and settles the correct MP cost", "[battle][core][cast]")
{
    auto state = rangedDuel();
    auto& caster = state.units.require(0);
    caster.damage.highestHitSinceLastUltimate = 19;
    configureActionPlan(state).normalSkill.id = 101;
    auto pending = framePendingCastAction();
    pending.skillPlan.soundId = 55;
    caster.vitals.maxMp = 100;
    int expectedMp{};
    int expectedHighestHit{};
    SECTION("normal cast adds MP after regeneration")
    {
        caster.vitals.mp = 0;
        expectedMp = state.castConfig.normalCastMpDelta + 1;
        expectedHighestHit = 19;
        setTrackedPendingCast(state, 0, pending);
    }
    SECTION("ultimate spends its full bar")
    {
        caster.vitals.mp = 100;
        setTrackedPendingCast(state, 0, pending, true);
    }

    const auto frame = runBattleFrame(state);
    CHECK_FALSE(caster.pendingCast);
    CHECK(caster.vitals.mp == expectedMp);
    CHECK(caster.damage.highestHitSinceLastUltimate == expectedHighestHit);
    CHECK(frame.attackSoundIds == std::vector<int>{55});
    CHECK(findVisualEvent(frame, BattleVisualEventType::ProjectileSpawned, 0));
    REQUIRE(state.attacks.active.size() == 1);
    CHECK(state.attacks.active.front().state.skillId == 101);
    CHECK(state.attacks.active.front().state.attackSourceUnitId == 0);
    CHECK(state.pending.attacks.empty());
    CHECK(state.pending.damage.empty());
    const auto spawns = [](const BattleGameplayEvent& event)
    {
        return event.type == BattleGameplayEventType::AttackSpawned && event.sourceUnitId == 0;
    };
    CHECK(std::ranges::count_if(frame.gameplayEvents, spawns) == 1);
    CHECK(std::ranges::none_of(runBattleFrame(state).gameplayEvents, spawns));
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_CommitsRuntimeAutoUltimateReadyInsideCore", "[battle][core][breakthrough]")
{
    auto state = projectileBattle(70, 100);
    configureActionPlan(state, 1);
    addTestPeriodicAutoUltimateRule(state, 1);

    auto result = runBattleFrame(state);

    REQUIRE(state.pending.attacks.size() == 1);
    CHECK(state.pending.attacks[0].initial.attackSourceUnitId == 1);
    CHECK(state.pending.attacks[0].initial.skillId == 401);
    CHECK(state.pending.attacks[0].initial.additionalHitStrengthPcts == std::vector<int>{35, 35, 35});
    CHECK(std::any_of(
        result.logEvents.begin(),
        result.logEvents.end(),
        [](const BattleLogEvent& event)
        {
            return event.type == BattleLogEventType::Status
                && event.sourceUnitId == 1
                && BattleLogTest::textOf(event) == "自動絕招·絕招";
        }));
    REQUIRE(result.attackSoundIds.size() == 1);
    CHECK(result.attackSoundIds[0] == 55);
}

TEST_CASE("BattleFrameRunner_AutoUltimateUsesTypedPlanCommitModifiersAndTrackedContext", "[battle][core][effect][auto-ultimate]")
{
    auto state = projectileBattle(70, 100);
    configureActionPlan(state, 1);
    addTestPeriodicAutoUltimateRule(state, 1);

    const EffectSourceBinding binding{
        .kind = EffectSourceKind::Magic,
        .sourceId = 401,
        .ownerUnitId = 1,
        .sourceTeam = 1,
    };
    state.effectRules.append(binding, EffectRule{
        .id = {1}, .event = EffectEvent::CastPlanned,
        .actions = {SetCastMpCostAction{15}, ModifyAttackAction{{.strengthPct = 50}}}});
    state.effectRules.append(binding, EffectRule{
        .id = {2}, .event = EffectEvent::AttackCommitted, .actions = {ModifyAttackAction{{.strengthPct = 133}}}});
    state.effectRules.append(binding, EffectRule{
        .id = {3}, .event = EffectEvent::UltimateCommitted,
        .actions = {ModifyAttackAction{{.strengthPct = 50}},
            ChangeResourceAction{.resource = BattleResource::Shield, .amount = {.flat = 7}, .kind = ResourceChangeKind::Grant},
            DealDamageAction{.amount = {.flat = 9}, .kind = BattleDamageKind::Effect}}});

    REQUIRE(state.units.require(1).vitals.mp < state.units.require(1).vitals.maxMp);
    const int shieldBefore = state.units.require(1).shield;
    runBattleFrame(state);

    CHECK(state.effectRules.activationCount(binding, { 1 }) == 1);
    CHECK(state.effectRules.activationCount(binding, { 2 }) == 1);
    CHECK(state.effectRules.activationCount(binding, { 3 }) == 1);
    CHECK(state.units.require(1).shield == shieldBefore + 7);
    REQUIRE(state.pending.damage.size() == 1);
    CHECK(state.pending.damage[0].request.defenderUnitId == 1);
    CHECK(state.pending.damage[0].request.baseDamage == 9);
    REQUIRE(state.pending.attacks.size() == 1);
    CHECK(state.pending.attacks[0].initial.strengthPct == 33);
    CHECK(state.pending.attacks[0].initial.additionalHitStrengthPcts == std::vector<int>{11, 11, 11});

    const auto& root = state.pending.attacks[0];
    REQUIRE(root.provenance.cast.valid());
    CHECK(root.provenance.cast.ultimate);
    CHECK(root.provenance.cast.magicId == 401);
    CHECK(root.provenance.rootAttack);
    // The manually injected hit still owns a live attack token during its
    // post-impact lifetime, so its independent root context remains valid.
    // Every retained context must still name an active cast; only the auto
    // ultimate context is relevant to the assertions below.
    REQUIRE(state.effectIntegration.casts.size() == 2);
    CHECK(std::ranges::all_of(
        state.effectIntegration.casts,
        [&](const auto& entry)
        {
            return state.castLifecycle.containsCast(entry.first);
        }));
    const auto context = state.effectIntegration.casts.find(root.provenance.cast.castId);
    REQUIRE(context != state.effectIntegration.casts.end());
    CHECK(context->second.originalTargetUnitId == 0);
    CHECK(context->second.skill.id == 401);
    CHECK(context->second.operationType == BattleOperationType::RangedProjectile);
    CHECK(state.castLifecycle.runtime(root.provenance.cast.castId).outstandingWork == 2);
    CHECK(std::ranges::count_if(state.castLifecycle.work(), [&](const auto& entry)
        {
            const auto& work = entry.second;
            return work.token.castId == root.provenance.cast.castId
                && work.kind == CastWorkKind::DelayedEffectCommand;
        }) == 1);
}

TEST_CASE("Auto ultimates preserve their native operation and honor equipment fan waves", "[battle][core][effect][auto-ultimate]")
{
    bool equipmentFan{};
    SECTION("ordinary ranged conversion") {}
    SECTION("equipment fan wave") { equipmentFan = true; }

    auto state = projectileBattle(70, 100);
    auto& cast = configureActionPlan(state, 1);
    cast.ultimateSkill.form = BattleAttackForm::Melee;

    addTestPeriodicAutoUltimateRule(state, 1);

    const EffectSourceBinding binding{
        .kind = equipmentFan ? EffectSourceKind::EquipmentSynergy : EffectSourceKind::Magic,
        .sourceId = equipmentFan ? 49 : 401,
        .ownerUnitId = 1,
        .sourceTeam = 1,
    };
    CastDeliveryAction forceRanged;
    forceRanged.rangeMode = equipmentFan ? CastRangeMode::Fan : CastRangeMode::Ranged;
    EffectRule rule;
    rule.id = { 1 };
    rule.event = EffectEvent::CastPlanned;
    rule.selector.kind = EffectSelectorKind::Self;
    rule.actions = { { forceRanged } };
    state.effectRules.append(binding, rule);

    runBattleFrame(state);

    CHECK(state.effectRules.activationCount(binding, { 1 }) == 0);
    REQUIRE_FALSE(state.pending.attacks.empty());
    const auto& attack = state.pending.attacks.front().initial;
    CHECK(attack.operationType == (equipmentFan ? BattleOperationType::RangedProjectile : BattleOperationType::Melee));
    CHECK(attack.attackForm == (equipmentFan ? BattleAttackForm::Fan : BattleAttackForm::Melee));
}

TEST_CASE("BattleFrameRunner launches allied seven star swords without interrupting the ally", "[battle][core][seven-star]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 1, 100, {400, 100}),
        runtimeUnitSnapshot(2, 0, 100, {100, 150}),
    });
    state.units.require(1).vitals.hp = 10000;
    state.units.require(1).vitals.maxHp = 10000;
    const auto rules = namedRules("[{類型: 七星歸一, 出招次數: 2, 武功威力: 300, 特效編號: 48}]");
    for (int owner : {0, 2})
    {
        state.units.require(owner).comboFacts.addApplied(12);
        state.effectRules.append({.kind = EffectSourceKind::Combo, .sourceId = 12,
            .ownerUnitId = owner, .sourceTeam = 0}, rules);
    }
    state.effectSourceNames[{EffectSourceKind::Combo, 12}] = "全真教";
    state.units.require(2).animation.cooldown = 100;
    configureActionPlan(state);
    std::vector<BattleLogEvent> volleyFrameLogs;
    for (int count = 0; count < 2; ++count)
    {
        auto pending = framePendingCastAction();
        pending.skillPlan.id = 301;
        setTrackedPendingCast(state, 0, std::move(pending), true);
        auto frame = runBattleFrame(state);
        if (count == 1)
            volleyFrameLogs = std::move(frame.logEvents);
    }
    const auto volleyLogs = std::ranges::count_if(volleyFrameLogs, [](const BattleLogEvent& log)
    {
        return BattleLogTest::textOf(log) == "觸發七星歸一";
    });
    CHECK(volleyLogs == 1);
    const auto volleyLog = std::ranges::find_if(volleyFrameLogs, [](const BattleLogEvent& log)
    {
        return BattleLogTest::textOf(log) == "觸發七星歸一";
    });
    REQUIRE(volleyLog != volleyFrameLogs.end());
    CHECK(volleyLog->sourceUnitId == 0);
    CHECK(volleyLog->targetUnitId == 1);
    CHECK(volleyLog->category == BattleLogCategory::Cast);
    CHECK(volleyLog->skillName == "七星歸一");
    CHECK(volleyLog->semanticSourceName == "全真教");
    std::set<int> shooters;
    BattleCastId allyCast;
    for (const auto& attack : state.attacks.active)
    {
        if (attack.provenance.propagation != CastPropagationPolicy::NoEffectRules) continue;
        shooters.insert(attack.state.attackSourceUnitId);
        CHECK(attack.provenance.cast.sourceUnitId == attack.state.attackSourceUnitId);
        if (attack.state.attackSourceUnitId == 2)
        {
            allyCast = attack.provenance.cast.castId;
            CHECK(attack.provenance.cast.parentCastId.has_value());
            CHECK(attack.provenance.cast.origin == CastOriginKind::AssistedAttack);
        }
        CHECK(attack.state.delivery == BattleAttackDelivery::Projectile);
        CHECK(attack.state.preferredTargetUnitId == 1);
        CHECK(attack.state.track);
        CHECK(attack.state.scriptedDamage == 0);
        CHECK(attack.state.payloadClass == BattleProjectilePayloadKind::Combat);
        REQUIRE(attack.state.potencySnapshot);
        CHECK(attack.state.potencySnapshot->magicPower == 300);
        CHECK(attack.castWork.valid());
        CHECK_FALSE(attack.provenance.mainHit);
    }
    CHECK(shooters == std::set<int>{0, 2});
    CHECK(state.units.require(2).animation.cooldown >= 98);
    REQUIRE(allyCast.valid());
    for (int frame = 0; frame < 150; ++frame)
        runBattleFrame(state);
    REQUIRE_FALSE(state.castLifecycle.containsCast(allyCast));
    const auto& retired = state.castLifecycle.runtime(allyCast);
    CHECK(retired.provenance.sourceUnitId == 2);
    CHECK(retired.aggregate.totalActualHpDamage > 0);
    CHECK(retired.aggregate.distinctHitUnitIds.contains(1));
    CHECK(retired.outstandingWork == 0);
}

TEST_CASE("Assisted effect attacks keep source hit rules without dispatching cast lifecycle rules",
          "[battle][core][cast][assisted-attack]")
{
    BattleCastLifecycle lifecycle;
    const auto reserveAssisted = [&](CastPropagationPolicy propagation)
    {
        const auto parent = lifecycle.beginCast({
            .sourceUnitId = 0,
            .magicId = 301,
            .ultimate = true,
            .origin = CastOriginKind::Ultimate,
            .propagation = CastPropagationPolicy::SourceRules,
        });
        BattleAttackSpawnRequest request{BattleAttackPayload(
            BattleAttackDelivery::Projectile,
            BattleProjectilePayloadKind::Combat,
            BattleAttackReflectionLineageKind::Ordinary)};
        request.initial.attackSourceUnitId = 2;
        request.initial.skillId = 301;
        request.provenance.rootAttack = false;
        request.provenance.mainHit = false;
        request.provenance.propagation = propagation;

        CoreDetail::reserveEffectAttack(lifecycle, parent.provenance, request);

        REQUIRE(request.provenance.cast.valid());
        CHECK(request.provenance.cast.sourceUnitId == 2);
        CHECK(request.provenance.cast.parentCastId == parent.provenance.castId);
        CHECK(request.provenance.cast.origin == CastOriginKind::AssistedAttack);
        CHECK(request.provenance.propagation == propagation);
        return request.provenance.cast.propagation;
    };

    CHECK(reserveAssisted(CastPropagationPolicy::SourceRules)
          == CastPropagationPolicy::SourceHitRulesOnly);
    CHECK(reserveAssisted(CastPropagationPolicy::SuppressUltimateRules)
          == CastPropagationPolicy::SourceHitRulesOnly);
    CHECK(reserveAssisted(CastPropagationPolicy::BorrowedUltimateRules)
          == CastPropagationPolicy::SourceHitRulesOnly);
    CHECK(reserveAssisted(CastPropagationPolicy::NoEffectRules)
          == CastPropagationPolicy::NoEffectRules);
}

TEST_CASE("Scheduled MP-bar ultimate heal fires once on scheduled release and ignores cancelled or automatic casts",
          "[battle][core][cast][scheduled-ultimate-heal][regression]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 50, {100, 100}),
        runtimeUnitSnapshot(1, 1, 100, {140, 100}),
        runtimeUnitSnapshot(2, 0, 50, {80, 120}),
    });
    configureActionPlan(state).ultimateSkill.travelUnits = 288;
    auto& caster = state.units.require(0);
    auto& ally = state.units.require(2);
    caster.vitals.mp = caster.vitals.maxMp;
    caster.star = 3;
    caster.animation.cooldown = 0;
    const auto binding = testOwnerRuleBinding(state, 0, 15);
    const auto rules = namedRules("[{類型: 施放絕招後治療, 每星治療: 10}]");
    state.effectRules.append(binding, rules);
    const auto activations = [&] { return state.effectRules.activationCount(binding, rules.front().id); };

    SECTION("scheduled release heals each ally once using the caster's stars")
    {
        runBattleFrame(state);
        CHECK(activations() == 0);
        CHECK(caster.vitals.hp == 50);
        CHECK(ally.vitals.hp == 50);

        const auto release = runToRelease(state);
        CHECK(activations() == 1);
        CHECK(caster.vitals.hp == 80);
        CHECK(ally.vitals.hp == 80);
        CHECK(hasHealLogEvent(release, 0));
        CHECK(hasHealLogEvent(release, 2));
        return;
    }
    SECTION("target dies during windup")
    {
        runBattleFrame(state);
        REQUIRE(caster.pendingCast);
        state.units.require(1).alive = false;
        runToRelease(state);
    }
    SECTION("periodic ultimate bypasses the MP bar")
    {
        caster.vitals.mp = 0;
        addTestPeriodicAutoUltimateRule(state, 0);
        runBattleFrame(state);
    }
    CHECK(activations() == 0);
    CHECK(caster.vitals.hp == 50);
    CHECK(ally.vitals.hp == 50);
}

TEST_CASE("Dynamic weapon proficiency uses copier stats and preserves explicit zero without fallback",
          "[battle][core][cast][proficiency][regression]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, { 100, 100, 0 }),
        runtimeUnitSnapshot(1, 1, 100, { 200, 100, 0 }),
    });
    state.units.require(1).vitals = { 1000, 1000, 0, 100 };
    auto& cast = configureActionPlan(state);
    cast.normalSkill.magicType = 2; // Sword
    cast.normalSkill.actProperty = 90; // Stale seed value that must NOT override unit proficiency.
    cast.normalSkill.form = BattleAttackForm::Ranged;
    cast.normalSkill.travelUnits = 288;
    state.units.require(0).animation.cooldown = 0;
    state.units.require(1).canAttack = false;

    int proficiency{};
    SECTION("explicit zero") {}
    SECTION("updated value") { proficiency = 77; }
    auto& caster = state.units.require(0);
    caster.actPropertiesByMagicType[2] = proficiency;
    runBattleFrame(state);
    REQUIRE(caster.pendingCast);
    CHECK(caster.pendingCast->skillPlan.actProperty == proficiency);
    runToRelease(state);
    REQUIRE_FALSE(state.attacks.active.empty());
    CHECK(state.attacks.active.back().state.skillAttackerActProperty == proficiency);
}
