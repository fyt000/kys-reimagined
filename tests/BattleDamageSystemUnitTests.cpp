#include "battle/BattleDamageSystem.h"
#include "ChessBattleEffectTypes.h"
#include "BattleCoreTestHelpers.h"

#include <catch2/catch_test_macros.hpp>

#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <limits>

using namespace KysChess::Battle;
using namespace KysChess;
using namespace KysChess::Battle::Test;

TEST_CASE("Attack potency uses fixed-point defense, floors damage at one and saturates large hits",
          "[battle][damage][regression]")
{
    const BattleAttackPotencySnapshot skill{90, 60};
    CHECK(skill.damageAgainst(30, -3) == 18);
    CHECK(skill.damageAgainst(-200, -3) == 1);
    CHECK(skill.damageAgainst(10000, -100) == 1);
    CHECK(BattleAttackPotencySnapshot{12, 0}.damageAgainst(6, 0) == 2);
    CHECK(BattleAttackPotencySnapshot{2820, 960}.damageAgainst(245, 0) == 728);
    CHECK(BattleAttackPotencySnapshot{4000, 1}.damageAgainst(BattleFixed::fromRaw(100'123'456), -3) == 972);
    CHECK(BattleAttackPotencySnapshot{50000, 2}.damageAgainst(BattleFixed::fromRaw(123'456'789), 3) == 12472);
    const BattleAttackPotencySnapshot large{4'294'967, 0};
    CHECK(large.damageAgainst(0, 0) == 1'073'741);
    CHECK(large.damageAgainst(BattleFixed::fromRaw(-4'294'967LL * BattleFixed::Scale + 1), 10)
        == std::numeric_limits<int>::max());
    CHECK(BattleAttackPotencySnapshot{4'294'966, 2}.damageAgainst(BattleFixed::fromRaw(123'456'789), 3) == 1'073'713);
    CHECK(BattleAttackPotencySnapshot{0, 12'884'901}.damageAgainst(245, 0) == 1'073'680);
}

TEST_CASE("magic base damage preserves fixed-point rounding for existing inputs",
          "[battle][damage][regression]")
{
    // Use the direct squared formula here, within the range where it fits in int64.
    const auto attack = GENERATE(0, 1, 17, 90, 1000, 2800);
    const auto magic = GENERATE(0, 1, 2, 60, 101);
    const auto defence = GENERATE(1LL, 30'123'456LL, 2'000'000'000LL);
    constexpr auto scale = BattleFixed::Scale;
    const auto power = attack * scale + magic * scale / 3;
    const auto squared = power * power / scale;
    const int base = static_cast<int>(squared / (power + defence) / 4);
    for (int variance : {-3, 0, 3})
    {
        CAPTURE(attack, magic, defence, variance);
        CHECK(BattleAttackPotencySnapshot{attack, magic}.damageAgainst(BattleFixed::fromRaw(defence), variance)
            == std::max(1, base + variance));
    }
}

TEST_CASE("Hit geometry combines travel, facing and skill proficiency at the contact", "[battle][damage][wave]")
{
    BattleHitResolutionInput input{.defenderFacing = {1, 0}, .resolvedBaseDamage = 100};
    BattleAttackHit event;
    auto& payload = event.payload;
    payload.totalFrame = 20;
    event.travelDecayPct = 80;
    CHECK(input.shapeDamage(event).toInt() == 100); // point blank
    event.frame = 10;
    CHECK(input.shapeDamage(event).toInt() == 60);
    event.frame = 20;
    CHECK(input.shapeDamage(event).toInt() == 20);
    payload.strengthPct = 130;
    CHECK(input.shapeDamage(event).toInt() == 26);
    payload.strengthPct = 20;
    CHECK(input.shapeDamage(event).toInt() == 4);

    payload.strengthPct = 200;
    payload.position = {-1, 0};
    payload.skillId = 1;
    event.travelDecayPct = 30;
    event.frame = 10;
    input.attackerActProperty = 150;
    input.defenderActProperty = 50;
    CHECK(input.shapeDamage(event).raw() == 293'250'000);
}

TEST_CASE("Fan contact uses the incoming wave direction for side and back damage", "[battle][damage][fan-wave]")
{
    BattleHitResolutionInput input{.defenderPosition = {160, 80}, .resolvedBaseDamage = 100};
    BattleAttackHit event;
    event.payload.attackForm = BattleAttackForm::Fan;
    event.payload.position = input.defenderPosition;
    event.payload.velocity = {0, 50};
    input.defenderFacing = {0, -1};
    CHECK(input.shapeDamage(event).toInt() == 100);
    input.defenderFacing = {1, 0};
    CHECK(input.shapeDamage(event).toInt() == 120);
    input.defenderFacing = {0, 1};
    CHECK(input.shapeDamage(event).toInt() == 150);
    input.ignoreFacing = true;
    CHECK(input.shapeDamage(event).toInt() == 100);
}

TEST_CASE("Travel decay preserves large fixed-point damage values", "[battle][damage][regression]")
{
    BattleHitResolutionInput input{.defenderFacing = {1, 0}, .resolvedBaseDamage = std::numeric_limits<int>::max()};
    BattleAttackHit event{.frame = 1, .travelDecayPct = 30};
    event.payload.totalFrame = 50;
    CHECK(input.shapeDamage(event).raw() == 2'134'598'745'118'000LL);
}

TEST_CASE("BattleDamageSystem_ExecuteThreshold_UsesProjectedHpAfterPendingDamage", "[battle][damage][unit]")
{
    BattleDamageRequest request{.executeThresholdPct = 20};
    const BattleUnitVitals defender{60, 200};
    CHECK(request.wouldExecute(defender, 21));
    CHECK_FALSE(request.wouldExecute(defender, 20));
    CHECK_FALSE(request.wouldExecute(defender, 0));
    CHECK_FALSE(request.wouldExecute({2'000'000'000, 2'000'000'000}, 1'600'000'000));
    CHECK(request.wouldExecute({2'000'000'000, 2'000'000'000}, 1'600'000'001));
}

TEST_CASE("Normal stun credits only the extension and leaves longer skill stuns intact", "[battle][damage][stun]")
{
    auto state = duel();
    auto& target = state.units.require(1);
    const BattleDamageRequest hit{.attackerUnitId = 0, .defenderUnitId = 1, .acceptedHit = true,
        .stunFrames = 5, .stunStack = EffectStackPolicy::Refresh};
    CHECK(BattleDamageSystem::apply(state, hit, {}).stunFrames == 5);
    BattleStatusSystem::tick(state.units);
    BattleStatusSystem::tick(state.units);
    CHECK(BattleDamageSystem::apply(state, hit, {}).stunFrames == 2);
    CHECK(target.status.remainingFrames(BattleStatusKind::Stun) == 5);

    const BattleDamageRequest stun{.attackerUnitId = 0, .defenderUnitId = 1, .acceptedHit = true, .stunFrames = 28};
    CHECK(BattleDamageSystem::apply(state, stun, {}).stunFrames == 28);
    CHECK(BattleDamageSystem::apply(state, hit, {}).stunFrames == 0);
    CHECK(target.status.remainingFrames(BattleStatusKind::Stun) == 33);
}

TEST_CASE("Damage kinds select skill bonuses and flat defense independently", "[battle][damage]")
{
    using enum BattleDamageKind;
    const BattleDamageModifiers modifiers{
        .flatDamageIncrease = 10, .skillDamagePct = 25,
        .flatDamageReduction = 5, .damageReductionPct = 10,
    };
    for (const auto [kind, expected] : std::array{
             std::pair{Skill, 117}, std::pair{Physical, 94}, std::pair{Pure, 99},
             std::pair{Poison, 94}, std::pair{Bleed, 94}, std::pair{Effect, 94}})
    {
        CAPTURE(kind);
        auto state = duel();
        const auto result = BattleDamageSystem::apply(state, { 0, 1, 100, 0, kind }, modifiers);
        CHECK(result.resolvedDamageBeforeDefense == expected);
        CHECK(result.damageKind == kind);
    }
}

TEST_CASE("Percentage reductions share a budget across damage stages", "[battle][damage][reduction]")
{
    auto state = duel();
    auto& defender = state.units.require(1);
    defender.vitals = { 1000, 1000 };
    BattleDamageRequest hit{ 0, 1, 100 };
    BattleDamageModifiers modifiers;
    int expected = 20;
    int remaining = 2000;

    SECTION("fixed deductions precede conduction decay")
    {
        hit.baseDamage = 400;
        hit.finalDamageReductionPct = 50;
        modifiers.flatDamageReduction = 100;
        expected = 150;
        remaining = 5000;
    }
    SECTION("pre-resolved damage carries its budget into conduction and strengthening")
    {
        hit.baseDamage = 120;
        hit.finalDamageReductionPct = 50;
        hit.modifierPass = DamageModifierPass::None;
        hit.preResolvedDamageReductionBasisPoints = 7000;
        defender.damage.strengthening = { 0, 1, 50 };
        expected = 80;
    }
    SECTION("negative skill and damage-taken bonuses multiply")
    {
        hit.damageKind = BattleDamageKind::Skill;
        modifiers.skillDamagePct = -20;
        modifiers.damageTakenIncreasePct = -25;
        expected = 60;
        remaining = 6000;
    }
    SECTION("flat deductions have their own floor")
    {
        modifiers.flatDamageReduction = GENERATE(0, 90, 150);
        modifiers.damageReductionPct = 50;
        modifiers.damageTakenIncreasePct = -90;
        expected = std::max(0, 100 - modifiers.flatDamageReduction) / 5;
        if (expected == 0) remaining = 10000;
    }
    SECTION("stacking multipliers respect the cap")
    {
        modifiers.incomingMultipliers = { { 50, 3 } };
    }
    SECTION("large damage retains its exact fixed-point reduction")
    {
        hit.baseDamage = std::numeric_limits<int>::max();
        modifiers.damageReductionPct = 1;
        expected = static_cast<int>(static_cast<std::int64_t>(hit.baseDamage) * 99 / 100);
        remaining = 9900;
    }
    const auto result = BattleDamageSystem::apply(state, hit, modifiers);
    CHECK(result.resolvedDamageBeforeDefense == expected);
    CHECK(result.remainingDamageBasisPoints == remaining);
}

TEST_CASE("Status modifiers enter only the unresolved parts of a hit", "[battle][damage][status]")
{
    auto state = duel();
    auto& target = state.units.require(1);
    state.units.require(0).status.statuses.push_back(boundStatusBehaviorContribution(
        BattleStatusKind::BattleSpirit, battleSpiritStatusBehavior(5, 0), 0, 9101, 3));
    target.status.statuses = {
        boundStatusBehaviorContribution(BattleStatusKind::BattleSpirit, battleSpiritStatusBehavior(0, 7), 1, 9102, 3),
        boundStatusBehaviorContribution(BattleStatusKind::WitheredBone, catalogStatusBehavior(BattleStatusKind::WitheredBone), 0, 9103, 1, 2),
    };
    target.setShield(9);
    BattleDamageRequest hit{ 0, 1, 80, 0, BattleDamageKind::Skill };
    BattleDamageModifiers modifiers{
        .flatDamageIncrease = 7,
        .flatDamageReduction = 3, .damageReductionPct = 11,
    };
    int expected{};
    SECTION("full hit combines status and explicit percentage points before rounding")
    {
        expected = 81; // (80 * 1.15 + 7 - 3) * 0.68 * 1.25
    }
    SECTION("only the defender's statuses are pending")
    {
        hit.modifierPass = DamageModifierPass::DefenderStatuses;
        expected = 79;
    }
    SECTION("an already resolved hit still encounters the shield")
    {
        hit.modifierPass = DamageModifierPass::None;
        expected = 80;
    }
    const auto result = BattleDamageSystem::apply(state, hit, modifiers);
    CHECK(result.resolvedDamageBeforeDefense == expected);
    CHECK(result.shieldAbsorbed == 9);
    CHECK(result.finalHpDamage == expected - 9);
}

TEST_CASE("Strengthening spends separate attack and defense charges on eligible hits", "[battle][damage][talent]")
{
    auto state = duel();
    auto& target = state.units.require(1);
    auto& attack = state.units.require(0).damage.strengthening;
    auto& defense = target.damage.strengthening;
    attack = { 2, 2, 50 };
    defense = { 3, 3, 50 };
    BattleDamageRequest hit{ 0, 1, 100 };
    BattleDamageModifiers modifiers;
    bool spendsAttack = true;
    bool spendsDefense = true;
    int expected = 75;
    SECTION("ordinary damage") {}
    SECTION("the shield sees the reduced hit")
    {
        target.setShield(100);
        expected = 0;
    }
    SECTION("defense rounds an accepted hit to zero")
    {
        hit.baseDamage = 1;
        expected = 0;
    }
    SECTION("unaccepted or MP-only damage")
    {
        hit.baseDamage = GENERATE(0, 100);
        hit.mpDamage = 5;
        modifiers.flatDamageReduction = 999;
        spendsAttack = spendsDefense = false;
        expected = 0;
    }
    SECTION("poison and bleed")
    {
        hit.damageKind = GENERATE(BattleDamageKind::Poison, BattleDamageKind::Bleed);
        spendsAttack = false;
        expected = 50;
    }
    SECTION("redirection")
    {
        hit.modifierPass = DamageModifierPass::None;
        hit.redirected = true;
        spendsAttack = false;
        expected = 50;
    }
    SECTION("the single hit limit still applies to pure damage")
    {
        hit.damageKind = BattleDamageKind::Pure;
        modifiers.maxHitPctMaxHp = 30;
        expected = 15;
    }
    const auto result = BattleDamageSystem::apply(state, hit, modifiers);
    CHECK(result.finalHpDamage == expected);
    CHECK(attack == BattleStrengthening{ 2 - spendsAttack, 2, 50 });
    CHECK(defense == BattleStrengthening{ 3, 3 - spendsDefense, 50 });
    if (result.shieldAbsorbed) CHECK(target.shield == 25);
}

TEST_CASE("Full blocks precede charges and the lowest, oldest hit cap", "[battle][damage][status]")
{
    auto state = duel();
    auto& defender = state.units.require(1);
    defender.invincible = 1;
    defender.damage.dualWieldBlocksRemaining = 1;
    defender.status.statuses = {
        boundStatusBehaviorContribution(BattleStatusKind::SingleHitCapLayer, singleHitCapStatusBehavior(30), 1, 100, 1, 1),
        boundStatusBehaviorContribution(BattleStatusKind::SingleHitCapLayer, singleHitCapStatusBehavior(15), 1, 101, 1, 3),
        boundStatusBehaviorContribution(BattleStatusKind::SingleHitCapLayer, singleHitCapStatusBehavior(15), 1, 102, 1, 2),
        boundStatusBehaviorContribution(BattleStatusKind::DamageBlockLayer, damageBlockStatusBehavior(), 1, 103, 2, 4),
    };
    state.units.require(0).damage.strengthening = { 1, 0, 50 };
    defender.damage.strengthening = { 0, 1, 50 };
    BattleDamageRequest hit{ 0, 1, 80 };
    defender.guardCharges = BattleGuardCharges{{2, 2, 25, 30, 1}, 2};
    BattleDamageModifiers modifiers{ .directAttack = true };
    const auto strike = [&] { return BattleDamageSystem::apply(state, hit, modifiers); };
    SECTION("execute bypasses every block, cap and redirect")
    {
        hit.executeThresholdPct = 100;
        modifiers.redirectHpDamage = true;
        const auto result = strike();
        CHECK(result.executed);
        CHECK(result.killed);
        CHECK(result.damageKind == BattleDamageKind::Execute);
        CHECK(result.finalHpDamage == 100);
        CHECK_FALSE(result.defenseStatusConsumed);
        CHECK_FALSE(result.defenseStrengthened);
        CHECK(defender.damage.dualWieldBlocksRemaining == 1);
        return;
    }
    SECTION("ordinary hits")
    {
        using enum BattleDamageBlock;
        for (const auto block : { Invincible, DualWield, Status, Status })
        {
            const auto result = strike();
            CHECK(result.block == block);
            CHECK_FALSE(result.guardPreventedDamage);
            CHECK(defender.guardCharges->charges == 2);
            CHECK_FALSE(result.attackStrengthened);
            CHECK_FALSE(result.defenseStrengthened);
            CHECK(result.defenseStatusConsumed.has_value() == (block == Status));
            defender.invincible = 0;
        }
        CHECK_FALSE(defender.status.has(BattleStatusKind::DamageBlockLayer));
        const auto guarded = strike();
        CHECK(guarded.guardPreventedDamage == 15);
        CHECK(defender.guardCharges->charges == 1);
        CHECK(guarded.attackStrengthened);
        CHECK(guarded.defenseStrengthened);
        CHECK(guarded.cappedAt == 15);
        REQUIRE(guarded.defenseStatusConsumed);
        CHECK(guarded.defenseStatusConsumed->binding.sourceId == 102);

        hit.baseDamage = 12;
        const auto small = strike();
        CHECK(small.finalHpDamage == 9);
        CHECK(defender.guardCharges->charges == 0);
        CHECK(small.cappedAt == 0);
        REQUIRE(small.defenseStatusConsumed);
        CHECK(small.defenseStatusConsumed->binding.sourceId == 101);
        hit.baseDamage = 80;
        CHECK(strike().finalHpDamage == 30);
        CHECK_FALSE(defender.status.has(BattleStatusKind::SingleHitCapLayer));
    }
}

TEST_CASE("Absorption and guard share a reduction limit before shields and redirection", "[battle][damage][absorption]")
{
    auto state = duel();
    auto& target = state.units.require(1);
    target.setShield(5);
    target.guardCharges = BattleGuardCharges{{1, 1, 20, 30, 1}, 1};
    BattleDamageModifiers modifiers{
        .damageReductionPct = 50,
        .directAttack = true,
        .redirectHpDamage = GENERATE(false, true),
    };
    auto& layers = state.effectCommands.damageAbsorptions;
    for (int percent : {25, 50, 50})
    {
        auto& layer = layers.emplace_back();
        layer.targetUnitId = 1;
        layer.absorbedPct = percent;
        layer.expiresFrameExclusive = 10;
    }
    const auto result = BattleDamageSystem::apply(state, { 0, 1, 100 }, modifiers);
    CHECK(result.guardPreventedDamage == 10);
    CHECK(result.remainingDamageBasisPoints == 2000);
    CHECK(layers[0].accumulatedDamage == 10);
    CHECK(layers[1].accumulatedDamage == 10);
    CHECK(layers[2].accumulatedDamage == 0);
    CHECK(result.shieldAbsorbed == 5);
    CHECK(target.shield == 0);
    CHECK(result.redirectedHpDamage == (modifiers.redirectHpDamage ? 15 : 0));
    CHECK(result.finalHpDamage + result.redirectedHpDamage == 15);
    CHECK(target.vitals.hp == 100 - result.finalHpDamage);
}

TEST_CASE("A lethal hit checks prevention, one recovery roll, feigned death and finally death",
          "[battle][damage][talent][chess]")
{
    auto state = duel();
    state.talentRandom = BattleRuntimeRandom(17);
    auto& defender = state.units.require(1);
    const bool recovers = GENERATE(false, true);
    defender.damage.deathPrevention = true;
    defender.damage.deathPreventionFrames = 20;
    defender.damage.lethalRecovery = BattleLethalRecovery{ recovers ? 100 : 0, 10, 7 };
    defender.damage.feignedDeath = BattleFeignedDeath{ .config = { .delayFrames = 30 } };
    const auto lethalHit = [&]
    {
        defender.invincible = 0;
        return BattleDamageSystem::apply(state, { 0, 1, 100 });
    };
    const auto first = lethalHit();
    CHECK(first.deathPreventionFrames == 20);
    CHECK(defender.vitals.hp == 1);
    CHECK(defender.invincible == 20);
    CHECK(state.talentRandom.rawDrawCount() == 0);

    auto next = lethalHit();
    CHECK(next.recoveryTested);
    CHECK(next.recoverySucceeded == recovers);
    if (recovers)
    {
        CHECK(defender.alive);
        CHECK(defender.vitals.hp == 10);
        CHECK(defender.invincible == 7);
        CHECK_FALSE(defender.damage.feignedDeath->used);
        next = lethalHit();
    }
    CHECK_FALSE(next.killed);
    CHECK_FALSE(defender.alive);
    CHECK(defender.vitals.hp == 0);
    CHECK(defender.feignedDeathFrames == 30);

    defender.feignedDeathFrames = 0;
    defender.alive = true;
    defender.vitals.hp = 10;
    CHECK(lethalHit().killed);
    CHECK(state.talentRandom.rawDrawCount() == 1);
}

TEST_CASE("Only accepted hits heal and drain, MP damage ignores HP defenses", "[battle][damage][heal]")
{
    auto state = duel();
    auto& attacker = state.units.require(0);
    auto& defender = state.units.require(1);
    attacker.vitals = { 80, 100, 0, 100 };
    defender.vitals.mp = 18;
    addTypedAttributeModifier(state, 0, BattleAttribute::MpRecoveryBonus, AttributeOperation::PercentagePointAdd, 50);
    BattleDamageRequest hit{ 0, 1, 10, 8 };
    hit.hpOnHit = 40;
    hit.mpOnHit = 10;
    hit.mpDrain = 20;
    SECTION("blocked")
    {
        defender.invincible = 3;
        const auto result = BattleDamageSystem::apply(state, hit);
        CHECK(result.finalMpDamage == 8);
        CHECK(defender.vitals.mp == 10);
        CHECK(attacker.vitals.hp == 80);
        CHECK(attacker.vitals.mp == 0);
        CHECK(result.hpRestored == 0);
    }
    SECTION("a shield accepts the hit even if no HP is lost")
    {
        const bool blocked = GENERATE(false, true);
        if (blocked) KysChess::Battle::Test::seedStatusClock(attacker.status, BattleStatusKind::MpBlocked, 3);
        defender.setShield(10);
        const auto result = BattleDamageSystem::apply(state, hit);
        CHECK(result.finalHpDamage == 0);
        CHECK(attacker.vitals.hp == 100);
        CHECK(result.mpDrained == 10);
        CHECK(defender.vitals.mp == 0);
        CHECK(attacker.vitals.mp == (blocked ? 0 : 30));
    }
}

TEST_CASE("Low HP prevents control before resistance and control shield are applied", "[battle][damage][status]")
{
    const bool lowHp = GENERATE(false, true);
    auto state = duel(lowHp ? 20 : 100);
    auto& target = state.units.require(1);
    target.status.controlResistancePct = 50;
    target.status.controlShield = 3;
    BattleDamageRequest hit{ 0, 1 };
    hit.acceptedHit = true;
    hit.stunFrames = 10;
    hit.bleedStacks = 1;
    hit.bleedMaxStacks = 3;
    hit.bleedProducer = BattleStatusSource{{EffectSourceKind::Combo, 101, 0}, EffectRuleId{101}};
    const auto result = BattleDamageSystem::apply(state, hit);
    CHECK(result.bleedStacks == 1);
    CHECK(result.bleedLimit == 3);
    CHECK(target.status.has(BattleStatusKind::Bleed));
    CHECK(target.status.controlShield == (lowHp ? 3 : 0));
    CHECK(target.status.remainingFrames(BattleStatusKind::Stun) == (lowHp ? 0 : 2));
}
