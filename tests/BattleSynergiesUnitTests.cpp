#include "BattleCoreTestHelpers.h"
#include "battle/BattleCoreDamage.h"
#include "battle/BattleEffectCommandSystem.h"
#include "battle/BattleResourceRules.h"
#include "battle/BattleSynergies.h"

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
    CHECK(target.synergy.chillReadyFrame == 240);
    fight.state.movement.frame = 239;
    fight.contact(fight.release(0, 1));
    CHECK(target.synergy.chill == 0);
    target.invincible = 0;
    fight.state.movement.frame = 240;
    fight.contact(fight.release(0, 1));
    CHECK(target.synergy.chill == 1);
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
        CHECK(fight.unit(2).synergy.chillReadyFrame == 300);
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

TEST_CASE("The lower volume snapshots on release and backlash consumes one cleansable wound", "[battle][synergy]")
{
    Fight fight{testBattle({runtimeUnitSnapshot(0, 0, 100), runtimeUnitSnapshot(1, 1, 100),
        runtimeUnitSnapshot(2, 1, 100), runtimeUnitSnapshot(3, 0, 100)})};
    auto& caster = fight.unit(0);
    caster.synergy = {.yinTier = 4, .yinComboId = 905};
    fight.unit(3).synergy = caster.synergy;
    auto hit = fight.release(0, 1, true, true);
    CHECK(caster.synergy.upperVolume);
    CHECK_FALSE(fight.unit(3).synergy.upperVolume);
    CHECK(fight.unit(3).synergy.combined(119));
    CHECK_FALSE(fight.unit(3).synergy.combined(120));
    fight.state.movement.frame = 121;
    auto& victim = fight.unit(1);
    SECTION("A status shield spends the only attempt")
    {
        victim.status.statusShield = DurationlessNegativeStatusShieldCost;
        fight.contact(hit);
        CHECK(victim.status.statusShield == 0);
        CHECK_FALSE(victim.status.has(BattleStatusKind::InternalInjury));
        hit.unitId = 2;
        fight.contact(hit);
        CHECK_FALSE(fight.unit(2).status.has(BattleStatusKind::InternalInjury));
    }
    SECTION("An existing wound leaves the next enemy eligible")
    {
        seedStatusClock(victim.status, BattleStatusKind::InternalInjury, 0, 0, 0);
        fight.contact(hit);
        hit.unitId = 2;
        fight.contact(hit);
        REQUIRE(fight.unit(2).status.has(BattleStatusKind::InternalInjury));
        fight.release(2, 0, true, true, 840);
        fight.release(2, 0);
        REQUIRE(fight.state.pending.damage.size() == 1);
        const auto& request = fight.state.pending.damage.front().request;
        CHECK(request.baseDamage == 75);
        CHECK(request.damageKind == BattleDamageKind::Effect);
        CHECK(request.attackerUnitId == 0);
        CHECK_FALSE(fight.unit(2).status.has(BattleStatusKind::InternalInjury));
    }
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
        SECTION("high tier wound returned by a non-member") { source.synergy.yinTier = 4; expected = 90; }
        SECTION("low tier wound returned by a high tier member")
        {
            source.synergy.yinTier = 2;
            caster.synergy.yinTier = 4;
            expected = 60;
        }
        source.synergy.yinComboId = 905;
        fight.contact(fight.release(0, 1));
        REQUIRE(caster.status.has(BattleStatusKind::InternalInjury));
        reverse();
        CHECK_FALSE(caster.status.has(BattleStatusKind::InternalInjury));
        fight.release(0, 1, false, false, 1000);
        REQUIRE(fight.state.pending.damage.size() == 1);
        CHECK(fight.state.pending.damage.front().request.baseDamage == expected);
        CHECK(fight.state.pending.damage.front().request.attackerUnitId == 1);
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

TEST_CASE("Wind uses the original aim, release speed and contact positions even after a kill", "[battle][synergy]")
{
    Fight fight{testBattle({runtimeUnitSnapshot(0, 0, 100, {100,100}), runtimeUnitSnapshot(1, 1, 100, {200,100}),
        runtimeUnitSnapshot(2, 1, 50, {308,136}), runtimeUnitSnapshot(3, 1, 50, {309,100}),
        runtimeUnitSnapshot(4, 1, 50, {200,137}), runtimeUnitSnapshot(5, 1, 50, {99,100})})};
    for (auto& unit : fight.state.units.all()) unit.motion.position += Pointf{2200, 2200};
    fight.unit(0).synergy = {.windTier = 6, .windComboId = 901};
    fight.unit(0).stats.speed = 109;
    fight.release(0, 1);
    auto hit = fight.release(0, 1, true, true);
    fight.unit(0).stats.speed = 180;
    fight.unit(0).motion.position = {100,400};
    hit.unitId = 2;
    CHECK_FALSE(qualifyContact(fight.state, fight.frame, hit));
    hit.unitId = 1;
    const auto gust = qualifyContact(fight.state, fight.frame, hit);
    REQUIRE(gust);
    CHECK(gust->windDamage == 32);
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
    fight.unit(0).synergy = {.windTier = 6, .windComboId = 901, .windReleases = 1};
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

TEST_CASE("Feud grants a single injury share per cast and a single payout for all enemies", "[battle][synergy]")
{
    Fight fight{testBattle({runtimeUnitSnapshot(0, 0, 100), runtimeUnitSnapshot(1, 0, 30),
        runtimeUnitSnapshot(2, 0, 30), runtimeUnitSnapshot(3, 0, 50), runtimeUnitSnapshot(4, 1, 100),
        runtimeUnitSnapshot(5, 1, 100)})};
    for (int id : {0, 1, 2})
    {
        fight.unit(id).synergy = {.feudTier = 4, .feudComboId = 923};
        fight.unit(id).comboFacts.addApplied(923);
    }
    fight.unit(0).vitals = {624,780};
    fight.unit(1).vitals = {30,100,81,100};
    const auto hit = fight.release(4, 0);
    BattlePendingDamageIntent intent{.request = {.attackerUnitId = 4, .defenderUnitId = 0,
        .damageKind = BattleDamageKind::Skill}, .canTriggerDefenderBlock = true, .effectOrigin = hit.provenance};
    auto reflection = intent;
    std::get<BattleAttackProvenance>(reflection.effectOrigin).cast.origin = CastOriginKind::Reflection;
    settleFeud(fight.state, fight.frame, reflection, {.finalHpDamage = 156});
    settleFeud(fight.state, fight.frame, intent, {.shieldAbsorbed = 156});
    CHECK(fight.unit(4).synergy.markedByComboId < 0);
    settleFeud(fight.state, fight.frame, intent, {.finalHpDamage = 156});
    CHECK(fight.unit(1).vitals.mp == 100);
    intent.request.defenderUnitId = 1;
    settleFeud(fight.state, fight.frame, intent, {.finalHpDamage = 10});
    CHECK(fight.unit(2).vitals.mp == 20);
    CHECK(fight.unit(4).synergy.markedByComboId == 923);
    fight.unit(5).synergy.markedByComboId = 923;
    fight.unit(4).alive = false;
    intent.request.attackerUnitId = 3;
    intent.request.defenderUnitId = 4;
    settleFeud(fight.state, fight.frame, intent, {.killed = true});
    CHECK(fight.unit(1).vitals.hp == 52);
    CHECK(fight.unit(2).vitals.hp == 52);
    CHECK(fight.unit(3).vitals.hp == 50);
    CHECK(fight.unit(5).synergy.markedByComboId < 0);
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
