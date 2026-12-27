#include "battle/BattleEffectAttackCastSystem.h"
#include "battle/BattleMath.h"
#include "BattleRuntimeStateTestHelpers.h"

#include "ChessBattleEffectParser.h"
#include "ChessVfxIds.h"
#include "ChessGameplayEffect.h"

#include <yaml-cpp/yaml.h>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>

using namespace KysChess;
using namespace KysChess::Battle;

namespace
{

BattleRuntimeState castBattle()
{
    using namespace KysChess::Battle::Test;
    auto state = testBattle({
        runtimeUnitSnapshot(1, 0, 100),
        runtimeUnitSnapshot(2, 1, 100, { 100, 0 }),
        runtimeUnitSnapshot(3, 1, 100, { 0, 100 }),
        runtimeUnitSnapshot(4, 1, 100, { -100, 0 }),
    });
    state.castConfig.minimumFacingNorm = 0.0001;
    return state;
}

BattleCastInput ultimateCast(BattleRuntimeState& state)
{
    return {state, state.units.require(1), state.units.require(2), {.id = 20}, true};
}

BattleAttackSpawnRequest baseAttack()
{
    BattleAttackSpawnRequest request{ BattleAttackPayload(
        BattleAttackDelivery::Projectile,
        BattleProjectilePayloadKind::Combat,
        BattleAttackReflectionLineageKind::Ordinary) };
    request.provenance.rootAttack = true;
    request.provenance.mainHit = true;
    request.initial.attackSourceUnitId = 1;
    request.initial.skillId = 20;
    request.initial.totalFrame = 30;
    request.initial.preferredTargetUnitId = 2;
    request.initial.position = { 0.0f, 0.0f, 0.0f };
    request.initial.velocity = { 10.0f, 0.0f, 0.0f };
    return request;
}

EffectCommand attackCommand(const AttackModification& action, int targetUnitId = 2,
    std::optional<int> damageOverride = {}, std::optional<ResolvedEffectAttackSource> source = {})
{
    return {
        .metadata = {
            .binding = {.kind = EffectSourceKind::Magic, .sourceId = 59, .ownerUnitId = 1, .sourceTeam = 0},
            .ruleId = EffectRuleId{1}, .event = EffectEvent::CastPlanned, .targetUnitId = targetUnitId},
        .value = ModifyAttackEffectCommand{action, source, damageOverride},
    };
}

void checkVelocity(const Pointf& velocity, double x, double y)
{
    CHECK(velocity.x == Catch::Approx(x).margin(0.0001));
    CHECK(velocity.y == Catch::Approx(y).margin(0.0001));
}

}  // namespace

TEST_CASE("BattleEffectAttackCastSystem applies piercing projectile sweep",
          "[battle][effect][attack_cast][projectile_sweep]")
{
    AttackModification action;
    action.projectileClearRadiusPct = 150;
    action.through = true;
    action.strengthPct = 100;
    auto state = castBattle();
    auto input = ultimateCast(state);
    std::pmr::vector<BattleAttackSpawnRequest> requests{baseAttack()};
    const std::array commands{ attackCommand(action) };
    BattleEffectAttackCastSystem::applyAttackCommands(input, requests, commands);
    REQUIRE(requests.size() == 1);
    const auto& payload = requests.front().initial;
    CHECK(payload.projectileClearRadiusPct == 150);
    CHECK(payload.through);
    CHECK(payload.strengthPct == 100);
}

TEST_CASE("BattleEffectAttackCastSystem expands Wuhu Shanxing into one shared-hit group",
          "[battle][effect][attack_cast]")
{
    auto state = castBattle();
    auto input = ultimateCast(state);
    std::pmr::vector<BattleAttackSpawnRequest> requests{baseAttack()};

    AttackModification action;
    action.pattern.kind = AttackPatternKind::Fan;
    action.pattern.projectileCount = 5;
    action.pattern.spreadDegrees = 180;
    action.strengthPct = 60;
    action.through = true;
    action.mainHit = true;
    action.sameTargetHitLimit = 1;
    action.propagation = CastPropagationPolicy::SourceHitRulesOnly;
    const std::array commands{ attackCommand(action) };
    state.effectIntegration.nextSharedHitGroupId = 41;

    BattleEffectAttackCastSystem::applyAttackCommands(input, requests, commands);

    REQUIRE(requests.size() == 5);
    const auto& blades = requests;
    for (const auto& blade : blades)
    {
        CHECK(blade.initial.strengthPct == 60);
        CHECK(blade.initial.through);
        CHECK(blade.initial.additionalHitStrengthPcts.empty());
        CHECK(blade.provenance.sharedHitGroupId == 41);
    }
    CHECK(state.effectIntegration.nextSharedHitGroupId == 42);
    checkVelocity(blades[0].initial.velocity, 0, -10);
    checkVelocity(blades[1].initial.velocity, 7.071068, -7.071068);
    checkVelocity(blades[2].initial.velocity, 10, 0);
    checkVelocity(blades[3].initial.velocity, 7.071068, 7.071068);
    checkVelocity(blades[4].initial.velocity, 0, 10);
}

TEST_CASE("BattleEffectAttackCastSystem appends Sanfen yu Liumai ceyi zhu dan",
          "[battle][effect][attack_cast]")
{
    auto state = castBattle();
    auto input = ultimateCast(state);

    const auto run = [&](int projectileCount)
    {
        std::pmr::vector<BattleAttackSpawnRequest> requests{baseAttack()};
        AttackModification action;
        action.pattern.kind = AttackPatternKind::Flanks;
        action.pattern.projectileCount = projectileCount;
        action.pattern.spreadDegrees = 30;
        action.mainHit = true;
        action.addToBaseAttack = true;
        action.propagation = CastPropagationPolicy::SourceHitRulesOnly;
        const std::array commands{ attackCommand(action) };
        BattleEffectAttackCastSystem::applyAttackCommands(input, requests, commands);
        return requests;
    };

    SECTION("三分追加兩道")
    {
        const auto requests = run(2);
        REQUIRE(requests.size() == 3);
        checkVelocity(requests[0].initial.velocity, 10.0, 0.0);
        checkVelocity(requests[1].initial.velocity, 9.659258, -2.58819);
        checkVelocity(requests[2].initial.velocity, 9.659258, 2.58819);
    }

    SECTION("六脈追加三道")
    {
        const auto requests = run(3);
        REQUIRE(requests.size() == 4);
        for (std::size_t index = 1; index < requests.size(); ++index)
        {
            CHECK(requests[index].provenance.mainHit);
        }
        checkVelocity(requests[1].initial.velocity, 9.914449, -1.305262);
        checkVelocity(requests[2].initial.velocity, 9.914449, 1.305262);
        checkVelocity(requests[3].initial.velocity, 9.659258, -2.58819);
    }
}

TEST_CASE("Outward flank launches clear a close target centered on the main projectile",
          "[battle][effect][attack_cast]")
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t nextId{};
    REQUIRE(parseGameplayEffects(YAML::Load(R"(
- {類型: 追加側翼攻擊, 側翼數: 3, 展開角度: 120, 傷害百分比: 60, 側翼起點偏移單位: 40}
)"), effects, rules, nextId, "測試"));
    REQUIRE(rules.size() == 1);
    const auto& flanks = std::get<ModifyAttackAction>(rules.front().actions.front());

    auto state = castBattle();
    auto input = ultimateCast(state);
    input.position = {10.0f, 20.0f};
    state.units.require(2).motion.position = {10.0f, 97.0f};
    auto main = baseAttack();
    main.initial.position = {10.0f, 92.0f};
    main.initial.velocity = {0.0f, 10.0f};
    main.initial.preferredTargetUnitId = -1;
    std::pmr::vector<BattleAttackSpawnRequest> requests{main};
    const std::array commands{attackCommand(flanks)};
    BattleEffectAttackCastSystem::applyAttackCommands(input, requests, commands);

    const auto& shots = requests;
    REQUIRE(shots.size() == 4);
    const auto& center = shots.front().initial;
    CHECK(center.position.x == main.initial.position.x);
    CHECK(center.position.y == main.initial.position.y);
    checkVelocity(center.velocity, 0.0, 10.0);
    CHECK(shots[1].initial.position.x == Catch::Approx(86.0));
    CHECK(shots[2].initial.position.x == Catch::Approx(-66.0));
    CHECK(shots[3].initial.position.x == Catch::Approx(112.35383));
    constexpr double hitRadius = 72.0;
    CHECK(battlePointSegmentWithinRadius(input.target.motion.position, center.position,
        center.position + center.velocity, hitRadius));
    for (std::size_t i = 1; i < shots.size(); ++i)
    {
        const auto& flank = shots[i].initial;
        CHECK(flank.strengthPct == 60);
        CHECK_FALSE(battlePointSegmentWithinRadius(input.target.motion.position, flank.position,
            flank.position + flank.velocity, hitRadius));
    }
}

TEST_CASE("BattleEffectAttackCastSystem schedules Taiyue tong luo dian san duan yanchi",
          "[battle][effect][attack_cast]")
{
    auto state = castBattle();
    auto input = ultimateCast(state);
    std::pmr::vector<BattleAttackSpawnRequest> requests{baseAttack()};
    requests.front().initial.additionalHitStrengthPcts = {30, 20};

    AttackModification action;
    action.pattern.kind = AttackPatternKind::SamePointSequence;
    action.pattern.projectileCount = 3;
    action.pattern.intervalFrames = 10;
    action.strengthPct = 50;
    action.targets = AttackTargetPolicy::SamePoint;
    action.addToBaseAttack = true;
    action.propagation = CastPropagationPolicy::SourceHitRulesOnly;
    const std::array commands{ attackCommand(action) };

    BattleEffectAttackCastSystem::applyAttackCommands(input, requests, commands);

    REQUIRE(requests.size() == 4);
    CHECK(requests[1].spawnDelayFrames == 10);
    CHECK(requests[2].spawnDelayFrames == 20);
    CHECK(requests[3].spawnDelayFrames == 30);
    for (std::size_t index = 1; index < requests.size(); ++index)
    {
        const auto& request = requests[index];
        CHECK(request.initial.strengthPct == 50);
        CHECK(request.initial.additionalHitStrengthPcts == std::vector<int>{15, 10});
        CHECK(request.initial.preferredTargetUnitId == -1);
        CHECK_FALSE(request.initial.requirePreferredTarget);
        checkVelocity(request.initial.velocity, 10.0, 0.0);
    }
}

TEST_CASE("BattleEffectAttackCastSystem resolves selected multi-target and echo attacks deterministically",
          "[battle][effect][attack_cast]")
{
    auto state = castBattle();
    auto input = ultimateCast(state);

    SECTION("多目標依選取順序發射")
    {
        std::pmr::vector<BattleAttackSpawnRequest> requests{ baseAttack() };
        AttackModification action;
        action.pattern.kind = AttackPatternKind::MultiTarget;
        action.pattern.projectileCount = 6;
        action.strengthPct = 60;
        action.targets = AttackTargetPolicy::SelectedTargets;
        action.propagation = CastPropagationPolicy::SourceHitRulesOnly;
        std::array commands{
            attackCommand(action, 2), attackCommand(action, 3), attackCommand(action, 4),
        };
        BattleEffectAttackCastSystem::applyAttackCommands(input, requests, commands);

        REQUIRE(requests.size() == 3);
        CHECK(requests[0].initial.preferredTargetUnitId == 2);
        CHECK(requests[1].initial.preferredTargetUnitId == 3);
        CHECK(requests[2].initial.preferredTargetUnitId == 4);
        checkVelocity(requests[0].initial.velocity, 10.0, 0.0);
        checkVelocity(requests[1].initial.velocity, 0.0, 10.0);
        checkVelocity(requests[2].initial.velocity, -10.0, 0.0);
    }

    SECTION("殘影追加至基礎攻擊並標示 Echo provenance")
    {
        std::pmr::vector<BattleAttackSpawnRequest> requests{ baseAttack() };
        requests[0].initial.preferredTargetUnitId = -1;
        AttackModification action;
        action.pattern.kind = AttackPatternKind::EchoNearestOthers;
        action.pattern.projectileCount = 2;
        action.strengthPct = 50;
        action.mainHit = false;
        action.targets = AttackTargetPolicy::SelectedTargets;
        action.addToBaseAttack = true;
        action.propagation = CastPropagationPolicy::NoEffectRules;
        std::array commands{
            attackCommand(action, 2), attackCommand(action, 3), attackCommand(action, 4),
        };
        BattleEffectAttackCastSystem::applyAttackCommands(input, requests, commands);

        REQUIRE(requests.size() == 3);
        CHECK(requests[0].provenance.mainHit);
        CHECK_FALSE(requests[1].provenance.mainHit);
        CHECK_FALSE(requests[2].provenance.mainHit);
        CHECK(requests[1].initial.preferredTargetUnitId == 3);
        CHECK(requests[2].initial.preferredTargetUnitId == 4);
        for (int index : { 1, 2 })
        {
            CHECK(requests[index].provenance.origin == BattleAttackOriginKind::Echo);
            CHECK(requests[index].provenance.propagation == CastPropagationPolicy::NoEffectRules);
        }
    }
}

TEST_CASE("BattleEffectAttackCastSystem attributes damage overrides to the correct source and target",
          "[battle][effect][attack_cast]")
{
    auto state = castBattle();
    auto input = ultimateCast(state);
    auto prototype = baseAttack();
    auto& original = prototype.initial;
    SECTION("Ranged follow-ups")
    {
        original.additionalHitStrengthPcts = {35, 35, 35};
    }
    SECTION("Melee splash")
    {
        original.delivery = BattleAttackDelivery::Contact;
        original.attackForm = BattleAttackForm::Melee;
        original.sharedMeleeSplashCount = 1;
    }
    std::pmr::vector<BattleAttackSpawnRequest> requests{prototype};
    AttackModification action;
    action.pattern.kind = AttackPatternKind::Preserve;
    action.pattern.projectileCount = 1;
    action.strengthPct = 80;
    action.tracking = true;
    action.mainHit = false;
    action.sameTargetHitLimit = 2;
    action.targets = AttackTargetPolicy::SameTarget;
    action.propagation = CastPropagationPolicy::SuppressUltimateRules;
    action.addToBaseAttack = true;
    action.damageKind = BattleDamageKind::Pure;
    const std::array commands{ attackCommand(action, 4, 800) };

    BattleEffectAttackCastSystem::applyAttackCommands(input, requests, commands);

    REQUIRE(requests.size() == 2);
    CHECK(requests.front().initial.additionalHitStrengthPcts == original.additionalHitStrengthPcts);
    CHECK(requests.front().initial.sharedMeleeSplashCount == original.sharedMeleeSplashCount);
    const auto& extra = requests[1];
    CHECK(extra.initial.additionalHitStrengthPcts.empty());
    CHECK(extra.initial.sharedMeleeSplashCount == 0);
    CHECK(extra.initial.preferredTargetUnitId == 4);
    CHECK(extra.initial.requirePreferredTarget);
    CHECK(extra.initial.track);
    CHECK_FALSE(extra.provenance.mainHit);
    CHECK(extra.initial.strengthPct == 80);
    CHECK(extra.initial.scriptedDamage == 800);
    CHECK(extra.initial.payloadClass
        == BattleProjectilePayloadKind::ScriptedDamage);
    checkVelocity(extra.initial.velocity, -10.0, 0.0);
    CHECK(extra.initial.damageKind == BattleDamageKind::Pure);
    CHECK(extra.initial.scriptedDamageSource == commands.front().metadata.binding);
    CHECK(extra.provenance.sharedHitGroupId == 0);
}

TEST_CASE("BattleEffectAttackCastSystem rebases Fuqi Daofa projectile to its selected ally source",
          "[battle][effect][attack_cast][attack_source][couple_blade]")
{
    auto state = castBattle();
    auto input = ultimateCast(state);
    auto prototype = baseAttack();
    BattleAttackProvenance sourceAttackProvenance;
    sourceAttackProvenance.cast = {
        .rootCastId = BattleCastId{ 21 },
        .castId = BattleCastId{ 21 },
        .sourceUnitId = 1,
        .magicId = 62,
        .ultimate = true,
        .origin = CastOriginKind::Ultimate,
    };
    sourceAttackProvenance.attackId = BattleAttackId{ 34 };
    sourceAttackProvenance.origin = BattleAttackOriginKind::Initial;
    sourceAttackProvenance.rootAttack = true;
    prototype.provenance.cast = sourceAttackProvenance.cast;
    prototype.provenance.origin = sourceAttackProvenance.origin;
    prototype.castWork = {
        .id = BattleCastWorkId{ 55 },
        .castId = BattleCastId{ 21 },
    };
    prototype.initial.through = true;
    prototype.initial.track = true;
    std::pmr::vector<BattleAttackSpawnRequest> requests{ prototype };

    AttackModification action;
    action.pattern.kind = AttackPatternKind::Preserve;
    action.pattern.projectileCount = 1;
    action.strengthPct = 100;
    action.mainHit = true;
    action.targets = AttackTargetPolicy::SameTarget;
    action.propagation = CastPropagationPolicy::SuppressUltimateRules;
    action.addToBaseAttack = true;
    const std::array commands{
        attackCommand(action, 2, std::nullopt,
            ResolvedEffectAttackSource{
                .unitId = 7,
                .position = { 20.0f, 40.0f, 0.0f },
            }),
    };
    BattleEffectAttackCastSystem::applyAttackCommands(input, requests, commands, sourceAttackProvenance.attackId);

    REQUIRE(requests.size() == 2);
    CHECK(requests[0].provenance.cast.valid());
    CHECK(requests[0].castWork.valid());
    CHECK(requests[0].initial.attackSourceUnitId == 1);
    CHECK(requests[0].initial.position.x == 0.0f);
    CHECK(requests[0].initial.position.y == 0.0f);

    const auto& allyAttack = requests[1];
    CHECK(allyAttack.initial.attackSourceUnitId == 7);
    CHECK(allyAttack.initial.position.x == 20.0f);
    CHECK(allyAttack.initial.position.y == 40.0f);
    CHECK(allyAttack.initial.preferredTargetUnitId == 2);
    CHECK(allyAttack.initial.requirePreferredTarget);
    CHECK(allyAttack.initial.strengthPct == 100);
    CHECK_FALSE(allyAttack.provenance.cast.valid());
    CHECK(allyAttack.provenance.attackOrdinal == 0);
    CHECK_FALSE(allyAttack.provenance.rootAttack);
    CHECK(allyAttack.provenance.mainHit);
    CHECK(allyAttack.provenance.origin == BattleAttackOriginKind::CastDerived);
    REQUIRE(allyAttack.provenance.parentAttackId);
    CHECK(*allyAttack.provenance.parentAttackId == BattleAttackId{ 34 });
    CHECK(allyAttack.provenance.propagation
        == CastPropagationPolicy::SuppressUltimateRules);
    CHECK_FALSE(allyAttack.castWork.valid());
    CHECK(allyAttack.initial.through);
    CHECK(allyAttack.initial.track);
    checkVelocity(allyAttack.initial.velocity, 8.944272, -4.472136);

}

TEST_CASE("Independent volley projectiles discard the triggering skill payload", "[battle][effect][seven-star]")
{
    auto state = castBattle();
    auto input = ultimateCast(state);
    auto original = baseAttack();
    original.initial.delivery = BattleAttackDelivery::Contact;
    original.initial.remainingBounces = 4;
    original.initial.scriptedBleedStacks = 3;
    original.initial.through = true;
    original.initial.strengthPct = 300;
    original.spawnDelayFrames = 25;
    original.spiral.emplace();
    std::pmr::vector<BattleAttackSpawnRequest> requests{original};
    AttackModification action{
        .tracking = true,
        .mainHit = false,
        .targets = AttackTargetPolicy::SelectedTargets,
        .propagation = CastPropagationPolicy::NoEffectRules,
        .addToBaseAttack = true,
        .damageKind = BattleDamageKind::Physical,
        .independentProjectile = IndependentProjectile{48, 18, 120, 300}};
    const std::vector commands{attackCommand(action, 2, std::nullopt,
        ResolvedEffectAttackSource{.unitId = 5, .position = {0.0f, 50.0f, 0.0f}, .attack = 240})};
    BattleEffectAttackCastSystem::applyAttackCommands(input, requests, commands);
    REQUIRE(requests.size() == 2);
    const auto& shot = requests[1];
    CHECK(requests[0].initial.remainingBounces == 4);
    CHECK(shot.initial.delivery == BattleAttackDelivery::Projectile);
    CHECK(shot.initial.attackSourceUnitId == 5);
    CHECK(shot.initial.preferredTargetUnitId == 2);
    CHECK(shot.initial.position.y == 50.0f);
    CHECK(shot.initial.velocity.x > 0);
    CHECK(shot.initial.velocity.y < 0);
    CHECK(shot.initial.velocity.norm() == Catch::Approx(18));
    CHECK(shot.initial.scriptedDamage == 0);
    CHECK(shot.initial.payloadClass == BattleProjectilePayloadKind::Combat);
    REQUIRE(shot.initial.potencySnapshot);
    CHECK(shot.initial.potencySnapshot->effectiveAttack == 240);
    CHECK(shot.initial.potencySnapshot->magicPower == 300);
    CHECK(shot.initial.remainingBounces == 0);
    CHECK(shot.initial.scriptedBleedStacks == 0);
    CHECK_FALSE(shot.initial.through);
    CHECK_FALSE(shot.spiral);
    CHECK(shot.spawnDelayFrames == 0);
    CHECK(shot.initial.strengthPct == 100);
    CHECK(shot.provenance.propagation == CastPropagationPolicy::NoEffectRules);
}

TEST_CASE("Five wheel projectiles stay independent and do not concentrate on fewer targets",
          "[battle][effect][lore-equipment]")
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t nextId{};
    REQUIRE(parseGameplayEffects(YAML::Load(
        "[{類型: 五輪齊發, 出招次數: 3, 目標數: 5, 傷害百分比: 40}]"),
        effects, rules, nextId, "測試"));
    const auto& wheel = std::get<ModifyAttackAction>(rules.front().actions.front());
    auto state = castBattle();
    auto input = ultimateCast(state);
    auto original = baseAttack();
    original.initial.remainingBounces = 3;
    original.initial.scriptedBleedStacks = 4;
    original.initial.strengthPct = 300;
    std::pmr::vector<BattleAttackSpawnRequest> requests{original};
    const ResolvedEffectAttackSource source{.unitId = 1, .attack = 200};
    const std::vector commands{
        attackCommand(wheel, 2, std::nullopt, source),
        attackCommand(wheel, 3, std::nullopt, source)};
    BattleEffectAttackCastSystem::applyAttackCommands(input, requests, commands);
    REQUIRE(requests.size() == 3);
    CHECK(requests[1].initial.preferredTargetUnitId != requests[2].initial.preferredTargetUnitId);
    for (std::size_t i = 1; i < requests.size(); ++i)
    {
        const auto& shot = requests[i];
        CHECK(shot.initial.strengthPct == 40);
        CHECK(shot.initial.visualEffectId == KysChess::VFX_FIVE_WHEEL);
        CHECK(shot.initial.remainingBounces == 0);
        CHECK(shot.initial.scriptedBleedStacks == 0);
        REQUIRE(shot.initial.potencySnapshot);
        CHECK(shot.initial.potencySnapshot->effectiveAttack == 200);
        CHECK(shot.initial.potencySnapshot->magicPower == 0);
        CHECK(shot.provenance.propagation == CastPropagationPolicy::NoEffectRules);
    }
}
