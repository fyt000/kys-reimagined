#include "BattleCoreTestHelpers.h"
#include "battle/BattleCoreDamage.h"
#include "battle/BattleEffectCommandSystem.h"
#include "battle/BattleResourceRules.h"
#include "battle/BattleSynergies.h"
#include "battle/BattleRuntimeEffects.h"
#include "ChessSynergyRules.h"

#include <catch2/generators/catch_generators.hpp>

using namespace KysChess;
using namespace KysChess::Battle;
using namespace KysChess::Battle::CoreDetail;
using namespace KysChess::Battle::Test;

namespace
{

struct Fight
{
    BattleRuntimeState state;
    std::array<std::byte, 16384> storage;
    BattleFrameContext frame{state, {}, storage};

    explicit Fight(BattleRuntimeState initial) : state(std::move(initial)) {}

    BattleRuntimeUnitRecord& unit(int id) { return state.units.require(id); }

    BattleAttackHit release(int owner, int target, bool ultimate = false, bool automatic = false, int power = 420)
    {
        const auto cast = state.castLifecycle.beginCast({.sourceUnitId = owner, .magicId = 800,
            .ultimate = ultimate, .origin = ultimate ? CastOriginKind::Ultimate : CastOriginKind::Normal}).provenance;
        state.effectIntegration.casts.try_emplace(cast.castId);
        BattleCastInput input{state, unit(owner), unit(target), {.id = cast.magicId, .magicPower = power}, ultimate};
        releaseSynergies(state, frame, input, cast, automatic, target, input.position);
        BattleAttackHit hit{.unitId = target, .provenance = {.cast = cast, .rootAttack = true}};
        hit.payload.attackSourceUnitId = owner;
        hit.payload.primaryTargetUnitId = target;
        hit.payload.damageKind = BattleDamageKind::Skill;
        return hit;
    }

    void contact(const BattleAttackHit& hit)
    {
        if (auto contact = qualifyContact(state, frame, hit))
            settleContact(state, frame, hit.payload.attackSourceUnitId, hit.unitId, *contact);
    }
};

}

TEST_CASE("Chill qualifies once per cast and freezes independently from burst damage", "[battle][synergy]")
{
    Fight fight{duel()};
    fight.unit(0).synergy = {.frostTier = 5, .frostComboId = 900};
    auto& target = fight.unit(1);
    target.vitals = {800, 800};
    auto first = fight.release(0, 1);
    target.invincible = 1;
    fight.contact(first);
    CHECK(target.synergy.chill == 0);
    target.invincible = 0;
    fight.contact(first);
    fight.contact(first);
    CHECK(target.synergy.chill == 1);
    auto second = fight.release(0, 1);
    const auto contact = qualifyContact(fight.state, fight.frame, second);
    REQUIRE(contact);
    SECTION("Invincibility earned on contact blocks only the separate burst")
    {
        target.invincible = 7;
        settleContact(fight.state, fight.frame, 0, 1, *contact);
        CHECK(target.status.remainingFrames(BattleStatusKind::Ice) == 60);
        applyDamageAndLifecycle(fight.state, fight.frame);
        CHECK(target.vitals.hp == 800);
    }
    SECTION("Control immunity below one quarter still allows damage")
    {
        target.vitals.hp = 180;
        settleContact(fight.state, fight.frame, 0, 1, *contact);
        CHECK_FALSE(target.controlled());
        applyDamageAndLifecycle(fight.state, fight.frame);
        CHECK(target.vitals.hp == 100);
    }
    CHECK(target.synergy.chill == 0);
    CHECK(target.synergy.chillReadyFrame == 180);
    fight.state.movement.frame = 179;
    fight.contact(fight.release(0, 1));
    CHECK(target.synergy.chill == 0);
    target.invincible = 0;
    fight.state.movement.frame = 180;
    fight.contact(fight.release(0, 1));
    CHECK(target.synergy.chill == 1);
}

TEST_CASE("Chill burst caps only the percentage damage above each tier's limit", "[battle][synergy]")
{
    Fight fight{duel()};
    const int tier = GENERATE(3, 5);
    const int hp = GENERATE(2800, 5000);
    fight.unit(0).synergy = {.frostTier = tier, .frostComboId = 900};
    fight.unit(1).vitals = {hp, hp};
    for (int i = 0; i < (tier == 5 ? 2 : 3); ++i)
        fight.contact(fight.release(0, 1));
    REQUIRE(fight.state.pending.damage.size() == 1);
    const int expected = tier == 3 ? 150 : hp == 2800 ? 280 : 350;
    CHECK(fight.unit(1).synergy.chillReadyFrame == (tier == 3 ? 240 : 180));
    CHECK(fight.state.pending.damage.front().request.baseDamage == expected);
}

TEST_CASE("Ice expires separately from stun and only natural thaw spreads within three tiles", "[battle][synergy]")
{
    Fight fight{testBattle({runtimeUnitSnapshot(0, 0, 100), runtimeUnitSnapshot(1, 1, 100, {100,100}),
        runtimeUnitSnapshot(2, 1, 100, {208,100}), runtimeUnitSnapshot(3, 1, 100, {209,100}),
        runtimeUnitSnapshot(4, 1, 100, {100,120})})};
    fight.unit(0).synergy = {.frostTier = 5, .frostComboId = 900};
    auto& center = fight.unit(1);
    seedStatusClock(center.status, BattleStatusKind::Ice, 1, 60, 0);
    center.status.find(BattleStatusKind::Ice)->synergyTier = 5;
    seedStatusClock(center.status, BattleStatusKind::Stun, 31);
    fight.unit(2).synergy.chill = 1;
    fight.unit(4).invincible = 2;
    SECTION("Chill immunity stops both direct hits and thaw spread before the burst")
    {
        auto& target = fight.unit(4);
        target.invincible = 0;
        target.synergy.chillImmune = true;
        fight.unit(2).synergy.chill = 0;
        fight.contact(fight.release(0, 4));
        CHECK(target.synergy.chill == 0);
        tickSynergies(fight.state, fight.frame, 60);
        CHECK(fight.unit(2).synergy.chill == 1);
        CHECK(target.synergy.chill == 0);
        CHECK_FALSE(target.status.has(BattleStatusKind::Ice));
        CHECK(fight.state.pending.damage.empty());
    }
    SECTION("Full health leaves the ice intact until its last tick")
    {
        CHECK(restoreBattleHp(fight.state, center, 100) == 0);
        CHECK(center.status.has(BattleStatusKind::Ice));
        tickSynergies(fight.state, fight.frame, 60);
        const auto& visuals = fight.frame.output.visualEvents;
        const auto wave = std::ranges::find(visuals, BattleVisualEventType::FrostBreak, &BattleVisualEvent::type);
        REQUIRE(wave != visuals.end());
        CHECK(wave->targetUnitId == center.id);
        CHECK(wave->frostSpreadRadius == 108);
        CHECK(fight.unit(2).status.remainingFrames(BattleStatusKind::Ice) == 60);
        CHECK(fight.unit(2).synergy.chillReadyFrame == 240);
        REQUIRE(fight.state.pending.damage.size() == 1);
        CHECK(fight.state.pending.damage[0].request.attackerUnitId == 0);
        CHECK(fight.unit(3).synergy.chill == 0);
        CHECK(fight.unit(4).synergy.chill == 0);
    }
    SECTION("The lower tier breaks in place")
    {
        center.status.find(BattleStatusKind::Ice)->synergyTier = 3;
        tickSynergies(fight.state, fight.frame, 60);
        const auto& visuals = fight.frame.output.visualEvents;
        REQUIRE(visuals.size() == 1);
        CHECK(visuals.front().type == BattleVisualEventType::FrostBreak);
        CHECK(visuals.front().frostSpreadRadius == 0);
        CHECK(fight.unit(2).synergy.chill == 1);
    }
    SECTION("One restored point cancels the wave")
    {
        center.vitals.hp = 99;
        CHECK(restoreBattleHp(fight.state, center, 100) == 1);
        CHECK_FALSE(center.status.has(BattleStatusKind::Ice));
        tickSynergies(fight.state, fight.frame, 60);
        CHECK_FALSE(std::ranges::contains(fight.frame.output.visualEvents,
            BattleVisualEventType::FrostBreak, &BattleVisualEvent::type));
        CHECK(fight.unit(2).synergy.chill == 1);
        CHECK(fight.state.pending.damage.empty());
    }
    CHECK_FALSE(center.status.has(BattleStatusKind::Ice));
    CHECK(center.status.remainingFrames(BattleStatusKind::Stun) == 30);
}

TEST_CASE("Nine Yin alternates training and healing on normal releases, never per hit", "[battle][synergy]")
{
    Fight fight{duel()};
    auto& member = fight.unit(0);
    member.synergy = {.yinTier = 2, .yinComboId = 905};
    member.vitals = {500, 1000};
    const auto checkTraining = [&](int percent)
    {
        for (auto attribute : {BattleAttribute::Attack, BattleAttribute::Defence, BattleAttribute::Speed})
            CHECK(effectAdjustedAttribute(fight.state, 0, attribute, 100) == 100 + percent);
    };

    fight.state.movement.frame = 119;
    auto upper = fight.release(0, 1);
    fight.contact(upper);
    fight.contact(upper);
    checkTraining(2);
    CHECK(member.vitals.hp == 500);
    CHECK_FALSE(fight.unit(1).status.has(BattleStatusKind::InternalInjury));

    fight.state.movement.frame = 120;
    fight.release(0, 1);
    checkTraining(2);
    CHECK(member.vitals.hp == 520);
    member.status.statuses.push_back(boundStatusBehaviorContribution(BattleStatusKind::HealingBlocked,
        persistentStatusBehavior({HealingReceivedAction{0}}), 1, 777));
    fight.release(0, 1);
    CHECK(member.vitals.hp == 520);
    member.status.clear(BattleStatusKind::HealingBlocked);

    fight.state.movement.frame = 239;
    fight.release(0, 1, true);
    checkTraining(2);
    CHECK(member.vitals.hp == 520);
    fight.state.movement.frame = 240;
    fight.release(0, 1);
    checkTraining(4);
    CHECK(member.vitals.hp == 540);
    fight.state.movement.frame = 299;
    for (int i = 0; i < 12; ++i) fight.release(0, 1);
    checkTraining(20);
    CHECK(member.vitals.hp == 540);
    CHECK(fight.state.effectCommands.attributeModifiers.size() == 3);
    CHECK(fight.state.random.rawDrawCount() == 0);
}

TEST_CASE("Soul shift needs a previous injury and shares its cooldown across members", "[battle][synergy]")
{
    Fight fight{testBattle({runtimeUnitSnapshot(0, 0, 100), runtimeUnitSnapshot(1, 1, 100),
        runtimeUnitSnapshot(2, 0, 100), runtimeUnitSnapshot(3, 1, 100)})};
    const auto stun = BattleStatusKind::Stun;
    auto& victim = fight.unit(1);
    fight.unit(0).synergy = {.yinTier = 4, .yinComboId = 905};
    fight.unit(2).synergy = fight.unit(0).synergy;
    auto first = fight.release(0, 1, true);
    fight.contact(first);
    fight.contact(first);
    REQUIRE(victim.status.has(BattleStatusKind::InternalInjury));
    CHECK_FALSE(victim.controlled());
    fight.contact(fight.release(2, 1));
    CHECK_FALSE(victim.controlled());
    SECTION("Only the original target is controlled, with no stacking from later hits")
    {
        fight.contact(fight.release(0, 3));
        auto ultimate = fight.release(2, 1, true);
        ultimate.unitId = 3;
        fight.contact(ultimate);
        CHECK_FALSE(fight.unit(3).controlled());
        ultimate.unitId = 1;
        fight.contact(ultimate);
        CHECK(victim.status.remainingFrames(stun) == 30);
        victim.status.clear(stun);
        fight.state.movement.frame = 239;
        fight.contact(fight.release(0, 1, true));
        CHECK_FALSE(victim.controlled());
        fight.state.movement.frame = 240;
        addTypedAttributeModifier(fight.state, 1, BattleAttribute::ControlResistance,
            AttributeOperation::PercentagePointAdd, 50);
        fight.contact(fight.release(0, 1, true));
        CHECK(victim.status.remainingFrames(stun) == 15);
    }
    SECTION("A control shield spends the attempt")
    {
        victim.status.controlShield = 30;
        fight.contact(fight.release(0, 1, true));
        CHECK(victim.status.controlShield == 0);
        fight.contact(fight.release(2, 1, true));
        CHECK_FALSE(victim.controlled());
    }
    SECTION("Two members cannot trigger soul shift")
    {
        fight.unit(0).synergy.yinTier = 2;
        fight.contact(fight.release(0, 1, true));
        CHECK_FALSE(victim.controlled());
    }
}

TEST_CASE("Upper volume counters each main cast once per defender", "[battle][synergy]")
{
    Fight fight{testBattle({runtimeUnitSnapshot(0, 0, 100), runtimeUnitSnapshot(1, 1, 100),
        runtimeUnitSnapshot(2, 1, 100)})};
    const auto injury = BattleStatusKind::InternalInjury;
    auto& attacker = fight.unit(0);
    auto& defender = fight.unit(1);
    defender.synergy = {.yinTier = 4, .yinComboId = 905, .combinedUntil = 120};
    fight.unit(2).synergy = defender.synergy;
    auto hit = fight.release(0, 1);
    SECTION("Each defender contributes a layer even if the same cast hits them again")
    {
        fight.contact(hit);
        fight.contact(hit);
        REQUIRE(attacker.status.has(injury));
        CHECK(attacker.status.find(injury)->stacks == 1);
        hit.unitId = 2;
        fight.contact(hit);
        fight.contact(hit);
        REQUIRE(attacker.status.find(injury)->stacks == 2);
        fight.release(0, 1, false, false, 1000);
        REQUIRE(fight.state.pending.damage.size() == 1);
        CHECK(fight.state.pending.damage.front().request.baseDamage == 200);
        CHECK(fight.state.pending.damage.front().request.attackerUnitId == 2);
        CHECK_FALSE(attacker.status.has(injury));
    }
    SECTION("Counter eligibility uses the contact time")
    {
        hit.unitId = 2;
        fight.state.movement.frame = 240;
        fight.contact(hit);
        CHECK_FALSE(attacker.status.has(injury));
    }
    SECTION("A status shield spends this defender's attempt")
    {
        attacker.status.statusShield = DurationlessNegativeStatusShieldCost;
        fight.contact(hit);
        fight.contact(hit);
        CHECK(attacker.status.statusShield == 0);
        CHECK_FALSE(attacker.status.has(injury));
        fight.contact(fight.release(0, 1));
        CHECK(attacker.status.has(injury));
    }
    SECTION("Invincible attackers cannot be wounded")
    {
        attacker.invincible = 1;
        fight.contact(hit);
        CHECK_FALSE(attacker.status.has(injury));
    }
    SECTION("Both volumes and chill can trigger on the same contact")
    {
        attacker.synergy = {.frostTier = 5, .frostComboId = 900, .yinTier = 2, .yinComboId = 905, .combinedUntil = 60};
        auto strike = fight.release(0, 1);
        fight.contact(strike);
        fight.contact(strike);
        REQUIRE(attacker.status.has(injury));
        REQUIRE(defender.status.has(injury));
        CHECK(attacker.status.find(injury)->synergyTier == 4);
        CHECK(defender.status.find(injury)->synergyTier == 2);
        CHECK(attacker.status.find(injury)->stacks == 1);
        CHECK(defender.status.find(injury)->stacks == 1);
        CHECK(defender.synergy.chill == 1);
    }
}

TEST_CASE("The lower volume snapshots eligibility on release and affects each enemy once", "[battle][synergy]")
{
    Fight fight{testBattle({runtimeUnitSnapshot(0, 0, 100), runtimeUnitSnapshot(1, 1, 100),
        runtimeUnitSnapshot(2, 1, 100), runtimeUnitSnapshot(3, 0, 100)})};
    auto& caster = fight.unit(0);
    caster.synergy = {.yinTier = 4, .yinComboId = 905};
    fight.unit(3).synergy = caster.synergy;
    auto hit = fight.release(0, 1, true, true);
    CHECK(fight.unit(3).synergy.combined(119));
    CHECK_FALSE(fight.unit(3).synergy.combined(120));
    fight.state.movement.frame = 121;
    auto& victim = fight.unit(1);
    SECTION("A status shield spends only the attempt against its owner")
    {
        victim.status.statusShield = DurationlessNegativeStatusShieldCost;
        fight.contact(hit);
        CHECK(victim.status.statusShield == 0);
        fight.contact(hit);
        CHECK_FALSE(victim.status.has(BattleStatusKind::InternalInjury));
        hit.unitId = 2;
        fight.contact(hit);
        CHECK(fight.unit(2).status.has(BattleStatusKind::InternalInjury));
    }
    SECTION("A full wound leaves the next enemy eligible")
    {
        seedStatusClock(victim.status, BattleStatusKind::InternalInjury, 0, 0, 0);
        victim.status.find(BattleStatusKind::InternalInjury)->stacks = 5;
        fight.contact(hit);
        hit.unitId = 2;
        fight.contact(hit);
        REQUIRE(fight.unit(2).status.has(BattleStatusKind::InternalInjury));
        fight.release(2, 0, true, true, 840);
        fight.release(2, 0);
        REQUIRE(fight.state.pending.damage.size() == 1);
        const auto& request = fight.state.pending.damage.front().request;
        CHECK(request.baseDamage == 84);
        CHECK(request.damageKind == BattleDamageKind::Effect);
        CHECK(request.attackerUnitId == 0);
        CHECK_FALSE(fight.unit(2).status.has(BattleStatusKind::InternalInjury));
    }
    SECTION("A shared cast released in the window adds one layer even after the window closes")
    {
        fight.state.movement.frame = 119;
        auto allyHit = fight.release(3, 1);
        fight.state.movement.frame = 120;
        fight.contact(hit);
        fight.contact(hit);
        const auto injury = BattleStatusKind::InternalInjury;
        REQUIRE(victim.status.has(injury));
        CHECK(victim.status.find(injury)->stacks == 1);
        fight.contact(fight.release(0, 1));
        CHECK(victim.status.find(injury)->stacks == 1);
        SECTION("A shield blocks the extra layer and spends the attempt")
        {
            victim.status.statusShield = DurationlessNegativeStatusShieldCost;
            fight.contact(allyHit);
            CHECK(victim.status.statusShield == 0);
            CHECK(victim.status.find(injury)->stacks == 1);
            allyHit.unitId = 2;
            fight.contact(allyHit);
            CHECK(fight.unit(2).status.has(injury));
        }
        SECTION("An ultimate triggers both layers with the minimum and rounding applied per layer")
        {
            fight.contact(allyHit);
            REQUIRE(victim.status.find(injury)->stacks == 2);
            const int power = GENERATE(100, 840);
            fight.release(1, 0, true, false, power);
            CHECK_FALSE(victim.status.has(injury));
            REQUIRE(fight.state.pending.damage.size() == 1);
            const auto& request = fight.state.pending.damage.front().request;
            CHECK(request.baseDamage == (power == 100 ? 80 : 168));
            CHECK(request.attackerUnitId == 3);
        }
    }
}

TEST_CASE("Five injury layers survive the window and trigger together on the next cast", "[battle][synergy]")
{
    Fight fight{duel()};
    const auto injury = BattleStatusKind::InternalInjury;
    auto& victim = fight.unit(1);
    fight.unit(0).synergy = {.yinTier = 4, .yinComboId = 905};
    fight.contact(fight.release(0, 1, true));
    for (int i = 0; i < 5; ++i)
        fight.contact(fight.release(0, 1));
    REQUIRE(victim.status.has(injury));
    REQUIRE(victim.status.find(injury)->stacks == 5);

    fight.state.movement.frame = 180;
    const bool ultimate = GENERATE(false, true);
    const int power = GENERATE(100, 840);
    fight.release(1, 0, ultimate, ultimate, power);
    CHECK_FALSE(victim.status.has(injury));
    fight.release(1, 0);
    REQUIRE(fight.state.pending.damage.size() == 1);
    const auto& request = fight.state.pending.damage.front().request;
    CHECK(request.baseDamage == (power == 100 ? 200 : 420));
    CHECK(request.attackerUnitId == 0);
}

TEST_CASE("Each enemy has one five-layer injury limit across lower-volume attackers", "[battle][synergy]")
{
    Fight fight{testBattle({runtimeUnitSnapshot(0, 0, 100), runtimeUnitSnapshot(1, 1, 100),
        runtimeUnitSnapshot(2, 1, 100), runtimeUnitSnapshot(3, 0, 100)})};
    const int tier = GENERATE(2, 4);
    fight.state.movement.frame = tier == 2 ? 120 : 240;
    const auto injury = BattleStatusKind::InternalInjury;
    fight.unit(0).synergy = {.yinTier = tier, .yinComboId = 905};
    fight.unit(3).synergy = fight.unit(0).synergy;
    for (int i = 0; i < 5; ++i)
        fight.contact(fight.release(i % 2 ? 3 : 0, 1));
    auto next = fight.release(3, 1);
    fight.contact(next);
    next.unitId = 2;
    fight.contact(next);
    REQUIRE(fight.unit(1).status.has(injury));
    CHECK(fight.unit(1).status.find(injury)->stacks == 5);
    REQUIRE(fight.unit(2).status.has(injury));
    CHECK(fight.unit(2).status.find(injury)->stacks == 1);
    fight.release(1, 0, false, false, 1000);
    REQUIRE(fight.state.pending.damage.size() == 1);
    CHECK(fight.state.pending.damage.front().request.baseDamage == (tier == 2 ? 300 : 500));
    CHECK_FALSE(fight.unit(1).status.has(injury));
    CHECK(fight.unit(2).status.has(injury));
}

TEST_CASE("The personal two-volume window does not reset an enemy's injury count", "[battle][synergy]")
{
    Fight fight{duel()};
    fight.state.movement.frame = 150;
    fight.unit(0).synergy = {.yinTier = 2, .yinComboId = 905};
    fight.contact(fight.release(0, 1));
    fight.contact(fight.release(0, 1, true));
    CHECK(fight.unit(0).synergy.combinedUntil == 210);
    fight.contact(fight.release(0, 1));
    fight.release(1, 0, false, false, 1000);
    REQUIRE(fight.state.pending.damage.size() == 1);
    CHECK(fight.state.pending.damage.front().request.baseDamage == 180);
}

TEST_CASE("Reversed synergy debuffs keep their original tier but credit the reversing caster",
    "[battle][synergy][reversal]")
{
    Fight fight{testBattle({runtimeUnitSnapshot(0, 0, 100, {100, 100}),
        runtimeUnitSnapshot(1, 1, 100, {120, 100}), runtimeUnitSnapshot(2, 0, 100, {50, 100})})};
    auto& source = fight.unit(0);
    auto& caster = fight.unit(1);
    const auto reverse = [&]
    {
        reduceEffectCommand(fight.state, {.metadata = {
            .binding = {.kind = EffectSourceKind::Magic, .sourceId = 777, .ownerUnitId = 1, .sourceTeam = 1},
            .ruleId = {1}, .event = EffectEvent::AttackCommitted, .targetUnitId = 1},
            .value = TransferDebuffsAction{3}});
    };
    SECTION("internal injury neither loses nor gains strength")
    {
        int expected{};
        SECTION("high tier wound returned by a non-member") { source.synergy.yinTier = 4; expected = 100; }
        SECTION("both layers return together")
        {
            source.synergy = {.yinTier = 4, .yinComboId = 905};
            fight.contact(fight.release(0, 1, true));
            expected = 200;
        }
        SECTION("low tier wound returned by a high tier member")
        {
            source.synergy.yinTier = 2;
            caster.synergy.yinTier = 4;
            source.synergy.combinedUntil = 300;
            expected = 60;
        }
        source.synergy.yinComboId = 905;
        fight.state.movement.frame = 240;
        fight.contact(fight.release(0, 1));
        REQUIRE(caster.status.has(BattleStatusKind::InternalInjury));
        reverse();
        CHECK_FALSE(caster.status.has(BattleStatusKind::InternalInjury));
        fight.release(0, 1, true, false, 1000);
        REQUIRE(fight.state.pending.damage.size() == 1);
        CHECK(fight.state.pending.damage.front().request.baseDamage == expected);
        CHECK(fight.state.pending.damage.front().request.attackerUnitId == 1);
    }
    SECTION("reversed layers join the recipient's existing injury up to five")
    {
        fight.state.movement.frame = 240;
        source.synergy = {.yinTier = 4, .yinComboId = 905};
        caster.synergy = source.synergy;
        const std::array incoming{fight.release(1, 0), fight.release(1, 0), fight.release(1, 0)};
        for (int i = 0; i < 3; ++i)
            fight.contact(fight.release(0, 1));
        for (const auto& hit : incoming)
            fight.contact(hit);
        reverse();
        CHECK_FALSE(caster.status.has(BattleStatusKind::InternalInjury));
        REQUIRE(source.status.has(BattleStatusKind::InternalInjury));
        CHECK(source.status.find(BattleStatusKind::InternalInjury)->stacks == 5);
    }
    SECTION("high tier ice still spreads on thaw")
    {
        source.synergy = {.frostTier = 5, .frostComboId = 900};
        caster.synergy.chill = 1;
        fight.contact(fight.release(0, 1));
        REQUIRE(caster.status.has(BattleStatusKind::Ice));
        reverse();
        REQUIRE(source.status.has(BattleStatusKind::Ice));
        source.status.find(BattleStatusKind::Ice)->remainingFrames = 1;
        fight.unit(2).synergy.chill = 1;
        tickSynergies(fight.state, fight.frame, 1);
        CHECK(fight.unit(2).status.remainingFrames(BattleStatusKind::Ice) == 60);
        REQUIRE(fight.state.pending.damage.size() == 2);
        CHECK(fight.state.pending.damage.back().request.attackerUnitId == 1);
    }
}

TEST_CASE("Automatic releases advance the same ensemble beat without harmony rolls", "[battle][synergy]")
{
    Fight fight{testBattle({runtimeUnitSnapshot(0, 0, 40), runtimeUnitSnapshot(1, 0, 30),
        runtimeUnitSnapshot(2, 0, 20), runtimeUnitSnapshot(3, 1, 99)})};
    fight.unit(0).synergy = {.ensembleTier = 6, .ensembleComboId = 902};
    fight.unit(1).synergy = fight.unit(0).synergy;
    fight.unit(0).shield = 90;
    fight.unit(1).shield = 20;
    seedStatusClock(fight.unit(0).status, BattleStatusKind::Stun, 20);
    seedStatusClock(fight.unit(1).status, BattleStatusKind::Ice, 25);
    fight.release(0, 3);
    fight.release(1, 3);
    fight.release(0, 3);
    CHECK(fight.state.teamSynergies[0].beats == 3);
    CHECK(fight.state.random.rawDrawCount() == 3);
    seedStatusClock(fight.unit(1).status, BattleStatusKind::InternalInjury, 0, 0, 3);
    fight.unit(1).status.find(BattleStatusKind::InternalInjury)->stacks = 2;
    const int mp = fight.unit(2).vitals.mp;
    fight.release(0, 3, true, true);
    CHECK(fight.state.random.rawDrawCount() == 3);
    CHECK(fight.unit(2).vitals.mp == mp);
    CHECK(fight.state.teamSynergies[0].beats == 0);
    CHECK(fight.unit(0).shield == 90);
    CHECK(fight.unit(1).shield == 50);
    CHECK(fight.unit(2).shield == 50);
    CHECK(fight.unit(0).animation.cooldown == 10);
    CHECK(fight.unit(1).animation.cooldown == 0);
    CHECK(fight.unit(2).animation.cooldown == 0);
    CHECK(fight.unit(0).controlled());
    CHECK(fight.unit(1).controlled());
    CHECK_FALSE(fight.unit(1).status.has(BattleStatusKind::InternalInjury));
    REQUIRE(fight.state.pending.damage.size() == 1);
    CHECK(fight.state.pending.damage.back().request.baseDamage == 1);
}

TEST_CASE("Late automatic ultimates queue backlash and ensemble damage for the next damage pass",
    "[battle][synergy][auto-ultimate]")
{
    auto state = rangedDuel({400, 100});
    configureActionPlan(state).ultimateSkill.magicPower = 840;
    addTestPeriodicAutoUltimateRule(state, 0, 2);
    auto& caster = state.units.require(0);
    auto& enemy = state.units.require(1);
    caster.synergy = {.ensembleTier = 4, .ensembleComboId = 902};
    state.teamSynergies[0].beats = 3;
    seedStatusClock(caster.status, BattleStatusKind::InternalInjury, 0, 0, enemy.id);

    runBattleFrame(state);
    REQUIRE(state.pending.attacks.empty());
    runBattleFrame(state);
    REQUIRE(state.pending.attacks.size() == 1);
    CHECK(state.pending.attacks.front().provenance.cast.ultimate);
    CHECK_FALSE(caster.status.has(BattleStatusKind::InternalInjury));
    CHECK(state.teamSynergies[0].beats == 0);
    CHECK(caster.shield == 50);
    CHECK(enemy.vitals.hp == 100);
    REQUIRE(state.pending.damage.size() == 2);
    CHECK(state.pending.damage[0].request.baseDamage == 50);
    CHECK(state.pending.damage[1].request.baseDamage == 2);

    runBattleFrame(state);
    CHECK(state.pending.damage.empty());
    CHECK(caster.shield == 0);
    CHECK(caster.vitals.hp == 100);
    CHECK(enemy.vitals.hp == 98);
}

TEST_CASE("Wind rolls at release, including automatic ultimates, and never rerolls on contact", "[battle][synergy]")
{
    Fight fight{duel()};
    const int tier = GENERATE(4, 6);
    const int luck = GENERATE(0, 50);
    fight.unit(0).synergy = {.windTier = tier, .windComboId = 901};
    if (luck) fight.unit(0).damage.lethalRecovery = BattleLethalRecovery{luck, 1, 120};
    fight.unit(0).stats.speed = 100;
    fight.state.random = BattleRuntimeRandom(2);
    BattleRuntimeRandom expected(2);
    for (int i = 0; i < 32; ++i)
    {
        const bool ready = expected.combatChance(tier == 4 ? 35 : 55, luck);
        const auto hit = fight.release(0, 1, i % 3 != 0, i % 3 == 2);
        REQUIRE(fight.state.random.rawDrawCount() == expected.rawDrawCount());
        CHECK(qualifyContact(fight.state, fight.frame, hit).has_value() == ready);
        CHECK_FALSE(qualifyContact(fight.state, fight.frame, hit));
        CHECK(fight.state.random.rawDrawCount() == expected.rawDrawCount());
    }
}

TEST_CASE("Wind uses the original aim, release speed and contact positions even after a kill", "[battle][synergy]")
{
    Fight fight{testBattle({runtimeUnitSnapshot(0, 0, 100, {100,100}), runtimeUnitSnapshot(1, 1, 100, {200,100}),
        runtimeUnitSnapshot(2, 1, 50, {344,190}), runtimeUnitSnapshot(3, 1, 50, {345,100}),
        runtimeUnitSnapshot(4, 1, 50, {200,191}), runtimeUnitSnapshot(5, 1, 50, {99,100})})};
    for (auto& unit : fight.state.units.all()) unit.motion.position += Pointf{2200, 2200};
    const int tier = GENERATE(4, 6);
    fight.unit(0).synergy = {.windTier = tier, .windComboId = 901};
    fight.unit(0).stats.speed = 109;
    fight.state.random = BattleRuntimeRandom(4); // First roll is 15.30%, below both thresholds.
    auto hit = fight.release(0, 1, true, true);
    fight.unit(0).stats.speed = 180;
    fight.unit(0).motion.position = {100,400};
    hit.unitId = 2;
    CHECK_FALSE(qualifyContact(fight.state, fight.frame, hit));
    hit.unitId = 1;
    const auto gust = qualifyContact(fight.state, fight.frame, hit);
    REQUIRE(gust);
    CHECK(gust->windDamage == 43);
    CHECK(gust->windTargets == std::vector<int>{1, 2});
    CHECK_FALSE(qualifyContact(fight.state, fight.frame, hit));
    fight.unit(1).alive = false;
    fight.unit(2).motion.position = {600,600};
    settleContact(fight.state, fight.frame, 0, 1, *gust);
    REQUIRE(fight.state.pending.damage.size() == 1);
    CHECK(fight.state.pending.damage.front().request.defenderUnitId == 2);
    CHECK(fight.state.pending.damage.front().request.damageKind == BattleDamageKind::Effect);
}

TEST_CASE("Wind ends at the outer half tile of the isometric board", "[battle][synergy]")
{
    Fight fight{duel()};
    fight.unit(0).synergy = {.windTier = 6, .windComboId = 901};
    fight.state.random = BattleRuntimeRandom(4);
    fight.unit(0).motion.position = {2304, 120};
    fight.unit(1).motion.position = {2304, 0};
    const auto gust = qualifyContact(fight.state, fight.frame, fight.release(0, 1));
    REQUIRE(gust);
    CHECK(gust->windStart.y == Catch::Approx(-36));
}

TEST_CASE("Escape uses settled health and ignores steering and shield points", "[battle][synergy]")
{
    Fight fight{duel()};
    auto& target = fight.unit(1);
    target.vitals = {421,840};
    target.synergy.escape = true;
    target.shield = 900;
    auto hit = fight.release(0, 1);
    hit.payload.primaryTargetUnitId = 2;
    hit.payload.preferredTargetUnitId = 1;
    CHECK_FALSE(avoidsCollateral(fight.state, fight.frame, hit, 1));
    target.vitals.hp = 420;
    CHECK(avoidsCollateral(fight.state, fight.frame, hit, 1));
    hit.payload.primaryTargetUnitId = 1;
    hit.payload.preferredTargetUnitId = -1;
    CHECK_FALSE(avoidsCollateral(fight.state, fight.frame, hit, 1));
    hit.payload.primaryTargetUnitId = 2;
    hit.payload.damageKind = BattleDamageKind::Effect;
    CHECK_FALSE(avoidsCollateral(fight.state, fight.frame, hit, 1));
}

TEST_CASE("Fortune refreshes on escape and empowers only the next released martial cast", "[battle][synergy][escape]")
{
    Fight fight{testBattle({runtimeUnitSnapshot(0, 0, 1000), runtimeUnitSnapshot(1, 1, 500),
        runtimeUnitSnapshot(2, 1, 500)})};
    auto& member = fight.unit(1);
    member.synergy.escape = true;
    member.vitals = {250, 500};
    auto& now = fight.state.movement.frame;
    auto incoming = fight.release(0, 2);
    const auto strike = [&](bool ultimate)
    {
        return BattlePendingDamageIntent{.request = {.attackerUnitId = 1, .defenderUnitId = 0,
            .baseDamage = 100, .damageKind = BattleDamageKind::Skill, .modifierPass = DamageModifierPass::None},
            .canTriggerDefenderBlock = true, .effectOrigin = fight.release(1, 0, ultimate).provenance};
    };
    auto earlier = strike(false);
    now = 10;
    REQUIRE(avoidsCollateral(fight.state, fight.frame, incoming, 1));
    CHECK(synergyStrikeBonus(fight.state, earlier) == 0);
    const int expiry = now + SynergyRules::fortuneFrames;
    REQUIRE(member.synergy.fortuneUntil == expiry);
    SECTION("A release at the expiry frame is too late")
    {
        now = expiry;
        CHECK(synergyStrikeBonus(fight.state, strike(false)) == 0);
    }
    SECTION("Refresh, healing and delayed hits preserve exactly one cast")
    {
        now = expiry - 1;
        REQUIRE(avoidsCollateral(fight.state, fight.frame, incoming, 1));
        member.vitals.hp = 500;
        now = expiry + 1;
        const auto boosted = strike(true);
        CHECK(member.synergy.fortuneUntil == 0);
        CHECK(synergyStrikeBonus(fight.state, strike(false)) == 0);
        now += SynergyRules::fortuneFrames;
        auto indirect = boosted;
        indirect.request.damageKind = BattleDamageKind::Effect;
        CHECK(synergyStrikeBonus(fight.state, indirect) == 0);
        fight.state.pending.damage.push_back(boosted);
        fight.state.pending.damage.push_back(boosted);
        applyDamageAndLifecycle(fight.state, fight.frame);
        CHECK(fight.unit(0).vitals.hp == 1000 - 2 * (100 + SynergyRules::fortuneDamagePct));
    }
}

TEST_CASE("Feud chains alternate martial attackers per target and cannot chain off their own damage", "[battle][synergy][feud]")
{
    Fight fight{testBattle({runtimeUnitSnapshot(0, 0, 500), runtimeUnitSnapshot(1, 0, 500),
        runtimeUnitSnapshot(2, 0, 500), runtimeUnitSnapshot(3, 1, 1000), runtimeUnitSnapshot(4, 1, 500)})};
    fight.unit(0).vitals = {50, 100, 0, 100};
    fight.unit(1).vitals = {100, 200, 0, 100};
    fight.unit(3).vitals = {800, 1000};
    const int tier = GENERATE(2, 4);
    for (int id : {0, 1})
        fight.unit(id).synergy = {.feudTier = tier, .feudComboId = 923};
    const auto strike = [&](int source, int target)
    {
        return BattlePendingDamageIntent{.request = {.attackerUnitId = source, .defenderUnitId = target,
            .baseDamage = 100, .damageKind = BattleDamageKind::Skill, .modifierPass = DamageModifierPass::None},
            .canTriggerDefenderBlock = true, .effectOrigin = fight.release(source, target).provenance};
    };
    const auto first = strike(0, 3);
    const auto second = strike(1, 3);
    auto& last = fight.unit(3).synergy.lastFeudAttackerId;
    const bool shielded = GENERATE(false, true);
    if (shielded) fight.unit(3).shield = 500;
    settleFeud(fight.state, fight.frame, first, {});
    CHECK(last == -1);
    fight.state.pending.damage.push_back(first);
    applyDamageAndLifecycle(fight.state, fight.frame);
    REQUIRE(last == 0);
    CHECK(fight.unit(0).vitals.hp == 50);
    CHECK(fight.unit(0).vitals.mp == 0);
    settleFeud(fight.state, fight.frame, first, {.finalHpDamage = 10});
    settleFeud(fight.state, fight.frame, strike(2, 3), {.finalHpDamage = 10});
    settleFeud(fight.state, fight.frame, strike(1, 4), {.finalHpDamage = 10});
    auto reflected = second;
    std::get<BattleAttackProvenance>(reflected.effectOrigin).cast.origin = CastOriginKind::Reflection;
    settleFeud(fight.state, fight.frame, reflected, {.finalHpDamage = 10});
    CHECK(last == 0);
    CHECK(fight.unit(4).synergy.lastFeudAttackerId == 1);
    CHECK(fight.state.pending.damage.empty());

    SECTION("Both tiers heal the pair and deal one follow-up against shields or health")
    {
        fight.state.pending.damage.push_back(second);
        applyDamageAndLifecycle(fight.state, fight.frame);
        CHECK(last == 1);
        const int damage = 200 + 10 * SynergyRules::feudDamagePct;
        CHECK(fight.unit(3).shield == (shielded ? 500 - damage : 0));
        CHECK(fight.unit(3).vitals.hp == (shielded ? 800 : 800 - damage));
        CHECK(fight.unit(0).vitals.hp == 50 + SynergyRules::feudHealPct);
        CHECK(fight.unit(1).vitals.hp == 100 + 2 * SynergyRules::feudHealPct);
        const int mp = tier == 4 ? SynergyRules::feudFourMp : 0;
        CHECK(fight.unit(0).vitals.mp == mp);
        CHECK(fight.unit(1).vitals.mp == mp);
        settleFeud(fight.state, fight.frame, first, {.finalHpDamage = 10});
        CHECK(fight.state.pending.damage.size() == 1);
    }
    SECTION("Defeat ends the chain without a payout")
    {
        fight.unit(3).alive = false;
        settleFeud(fight.state, fight.frame, second, {.finalHpDamage = 800, .killed = true});
        CHECK(last == -1);
        CHECK(fight.state.pending.damage.empty());
    }
}

TEST_CASE("Defensive luck caps the retry interval while keeping its draw", "[battle][synergy]")
{
    BattleRuntimeRandom actual(17), expected(17);
    for (int i = 0; i < 100; ++i)
    {
        const double first = expected.nextPercent();
        const bool success = first < 60 || expected.nextPercent() < 50;
        REQUIRE(actual.defensiveChance(60, 100, actual.nextPercent()) == success);
        REQUIRE(actual.rawDrawCount() == expected.rawDrawCount());
    }
    CHECK_FALSE(actual.defensiveChance(82, 100, 80));
    CHECK(actual.defensiveChance(82, 100, 79.99));
}
