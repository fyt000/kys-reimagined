#include "BattleWugongVfx.h"
#include "ChessGameContentData.h"
#include "battle/BattlePresentation.h"
#include "BattleSceneRenderMath.h"
#include "BattlePresentationEffects.h"
#include "BattleStatusVfx.h"
#include "ChessVfxIds.h"
#include "ChessGameContent.h"
#include "battle/BattleWaveGeometry.h"
#include "battle/BattleDamageQueue.h"

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>

using namespace KysChess;
using namespace KysChess::Battle;

TEST_CASE("Shared impact art follows delivery and clips reveal from the projectile head", "[battle][vfx][swarm]")
{
    BattleVfxProfile profile;
    profile.flight = {10, 4, {.5f, 1}};
    profile.impact = {14, 6};
    profile.meleeImpact = BattleVfxClip{20, 6};
    profile.chainImpact = BattleVfxClip{26, 4};
    CHECK(battleImpactClip(profile, BattleAttackForm::Ranged).start == 14);
    CHECK(battleImpactClip(profile, BattleAttackForm::Melee).start == 20);
    CHECK(battleImpactClip(profile, BattleAttackForm::Chain).start == 14);
    profile.chainImpactFrames = 9;
    CHECK(battleImpactClip(profile, BattleAttackForm::Chain).start == 26);
    CHECK(battleVfxFrame(profile.flight, BattleVfxPhase::Flight, 9, 4) == 11);
    CHECK(battleVfxFrame(profile.impact, BattleVfxPhase::Impact, 5.5f, 11) == 17);
    CHECK(battleVfxFrame(profile.impact, BattleVfxPhase::Impact, 11, 11) == 19);
    CHECK(battleVfxFrame({}, BattleVfxPhase::Flight, 0, 1) == -1);
    profile.bodyLength = 160;
    profile.shadow = BattleVfxShadow::Shaft;
    const float reveal = battleProjectileReveal(20, battleWugongBodyLength(profile) * .5f);
    CHECK(reveal == .5f);
    const auto shadow = battleProjectileShadow(profile, {100, 100}, {2, 0}, reveal, 1, .5f);
    REQUIRE(shadow);
    CHECK(shadow->center.x == 90);
    CHECK(shadow->along.x == 12);
    CHECK(shadow->across.y == 7);
    CHECK_FALSE(battleProjectileShadow(profile, {}, {1, 0}, 0, 1, 1));
}

TEST_CASE("Contact events and snapshots choose the same status cue", "[battle][vfx][swarm]")
{
    for (const auto kind : {BattleStatusKind::Poison, BattleStatusKind::Stun, BattleStatusKind::SwordGuard,
             BattleStatusKind::BattleSpirit})
    {
        BattleStatusVfx::Pulses contact, snapshot;
        BattleStatusVfxUnit after;
        after.marks[size_t(kind)] = 1;
        snapshot.transition({}, after, 1);
        contact.contact({1, BattleContactChange::Kind::Applied, kind}, 1);
        REQUIRE(contact.primary(1));
        REQUIRE(snapshot.primary(1));
        CHECK(contact.primary(1)->clip == snapshot.primary(1)->clip);
        snapshot.transition(after, {}, 50);
        if (kind == BattleStatusKind::Poison)
        {
            REQUIRE(snapshot.primary(50));
            CHECK(snapshot.primary(50)->clip == BattleCommonVfx::StatusRemoved);
        }
    }
    BattleStatusVfx::Pulses pulses;
    pulses.contact({1, BattleContactChange::Kind::Protected}, 1);
    REQUIRE(pulses.primary(1));
    CHECK(pulses.primary(1)->clip == BattleCommonVfx::StatusGuard);
    pulses.contact({1, BattleContactChange::Kind::Cleansed}, 2);
    REQUIRE(pulses.primary(2));
    CHECK(pulses.primary(2)->clip == BattleCommonVfx::CueCleanse);
}

namespace
{
struct ScopedVfxCatalogReset
{
    ScopedVfxCatalogReset() { setBattleVfxMetadataReader({}); }
    ~ScopedVfxCatalogReset() { setBattleVfxMetadataReader({}); }
};

constexpr std::string_view kSampleWugongJson = R"({
  "version": 1,
  "signature": false,
  "light": [166, 148, 121],
  "bodyLength": 148,
  "phases": {
    "cast":      { "start": 0,  "count": 10, "scale": [0.62, 0.62], "alpha": 0.90 },
    "flight":    { "start": 10, "count": 16, "scale": [0.54, 0.46], "alpha": 1.00 },
    "impact":    { "start": 26, "count": 16, "scale": [0.74, 0.74], "alpha": 1.00 },
    "dissipate": { "start": 42, "count": 10, "scale": [0.78, 0.78], "alpha": 0.85 },
    "wave":      { "start": 52, "count": 16, "scale": [1.00, 1.00], "alpha": 1.00 }
  }
})";

constexpr std::string_view kSampleCommonJson = R"({
  "version": 1,
  "clips": {
    "block":          { "start": 0,   "count": 18 },
    "evade":          { "start": 18,  "count": 18 },
    "death_blast":    { "start": 36,  "count": 14 },
    "poison_spread":  { "start": 50,  "count": 18 },
    "area_fire":      { "start": 68,  "count": 20 },
    "area_sand":      { "start": 88, "count": 16 },
    "area_ward":      { "start": 104, "count": 16 },
    "melee_contact":  { "start": 120, "count": 12 },
    "ground_slam":    { "start": 132, "count": 20 },
    "status_applied": { "start": 152, "count": 24 },
    "status_tick":    { "start": 176, "count": 24 },
    "status_removed": { "start": 200, "count": 24 },
    "status_break":   { "start": 224, "count": 24 },
    "status_mana":    { "start": 248, "count": 24 },
    "status_guard":   { "start": 272, "count": 24 },
    "cue_heal":       { "start": 296, "count": 10 },
    "cue_positive":   { "start": 306, "count": 15 },
    "cue_cleanse":    { "start": 321, "count": 15 },
    "cue_sword":      { "start": 336, "count": 12 },
    "cue_guardian":   { "start": 348, "count": 12 },
    "cue_fire":       { "start": 360, "count": 12 },
    "default_wave":   { "start": 372, "count": 16 }
  }
})";

constexpr std::string_view kSignatureWithStrikeJson = R"({
  "version": 1,
  "signature": true,
  "light": [204, 169, 108],
  "bodyLength": 150,
  "phases": {
    "cast":      { "start": 0,  "count": 8,  "scale": [0.80, 0.80], "alpha": 0.90 },
    "flight":    { "start": 8,  "count": 8,  "scale": [0.65, 1.50], "alpha": 1.00 },
    "impact":    { "start": 16, "count": 10, "scale": [0.82, 0.82], "alpha": 1.00 },
    "dissipate": { "start": 26, "count": 10, "scale": [0.78, 0.78], "alpha": 0.85 },
    "strike":    { "start": 36, "count": 16, "scale": [0.74, 0.74], "alpha": 1.00 }
  }
})";
} // namespace

TEST_CASE("Optional melee contact is checked against its own sprite range", "[battle][vfx]")
{
    auto json = std::string(kSignatureWithStrikeJson);
    json.insert(json.find("\"strike\""), R"("meleeImpact":{"start":52,"count":12,"scale":[0.7,0.8]},)");
    CHECK_FALSE(parseBattleVfxProfile(1, json, 63));
    const auto profile = parseBattleVfxProfile(1, json, 64);
    REQUIRE(profile);
    REQUIRE(profile->meleeImpact);
    CHECK(profile->meleeImpact->start == 52);
    CHECK(profile->meleeImpact->count == 12);
    CHECK(profile->meleeImpact->scale.y == .8f);
    CHECK(profile->impact.start == 16);
}

TEST_CASE("Melee hand azimuth follows the projected direction and never rolls", "[battle][vfx]")
{
    auto json = std::string(kSignatureWithStrikeJson);
    json.insert(json.find("\"strike\""), R"("pose":{"start":52,"count":32},)");
    CHECK_FALSE(parseBattleVfxProfile(1, json, 83));
    auto profile = parseBattleVfxProfile(1, json, 84);
    REQUIRE(profile);
    REQUIRE(profile->strikeSubject);
    for (int i = 0; i < 32; ++i)
    {
        const float angle = i * std::numbers::pi_v<float> / 16;
        const auto view = battleStrikeView(*profile, {std::cos(angle), .5f * std::sin(angle)}, 8, 14);
        CHECK(view.index == 52 + i);
        CHECK(view.angle == 0);
        CHECK(view.scale.x > 0);
    }
    CHECK(battleStrikeView(*profile, {1.f, -.001f}, 0, 14).index == 52);
    BattleAttackEffect effect;
    effect.WugongVfx = *profile;
    effect.WugongPhase = BattleVfxPhase::Strike;
    effect.SourceUnitId = 1;
    effect.Frame = 4;
    effect.RenderDirection = {1, 0};
    CHECK(std::ranges::distance(battleAttackSpriteSamples(effect, {50, 0})) == 1);
    json.insert(json.find("\"pose\""), R"("emblem":{"start":52,"count":8},)");
    CHECK_FALSE(parseBattleVfxProfile(1, json, 84));
}

TEST_CASE("Animal strikes mirror horizontally while their animation advances", "[battle][vfx]")
{
    auto json = std::string(kSignatureWithStrikeJson);
    json.insert(json.find("\"strike\""), R"("emblem":{"start":52,"count":10},)");
    auto profile = parseBattleVfxProfile(1, json, 62);
    REQUIRE(profile);
    const auto right = battleStrikeView(*profile, {.8f, .6f}, 0, 14);
    const auto left = battleStrikeView(*profile, {-.8f, .6f}, 13, 14);
    CHECK(right.index == 52);
    CHECK(left.index == 61);
    CHECK(right.scale.x == -left.scale.x);
    CHECK(left.scale.x < 0);
    CHECK(left.scale.y > 0);
    CHECK(left.angle == -right.angle);
    CHECK(std::abs(left.angle) < .5f);
}

TEST_CASE("Self-contained VFX package JSON parses phases, optional wave, light color, and body length", "[battle][vfx]")
{
    const auto profile = parseBattleVfxProfile(241, kSampleWugongJson);
    REQUIRE(profile);
    CHECK(profile->id == 241);
    CHECK_FALSE(profile->signature);
    CHECK(profile->shadow == BattleVfxShadow::None);
    std::string solid(kSampleWugongJson);
    solid.insert(1, R"("shadow":"shaft",)");
    const auto shaft = parseBattleVfxProfile(241, solid);
    REQUIRE(shaft);
    CHECK(shaft->shadow == BattleVfxShadow::Shaft);
    solid.replace(solid.find("shaft"), 5, "blade");
    const auto blade = parseBattleVfxProfile(241, solid);
    REQUIRE(blade);
    CHECK(blade->shadow == BattleVfxShadow::Blade);
    solid.replace(solid.find("blade"), 5, "invalid");
    CHECK_FALSE(parseBattleVfxProfile(241, solid));
    CHECK(profile->color.r == 166);
    CHECK(profile->color.g == 148);
    CHECK(profile->color.b == 121);
    CHECK(profile->cast.start == 0);
    CHECK(profile->cast.count == 10);
    CHECK(profile->flight.start == 10);
    CHECK(profile->flight.count == 16);
    CHECK(profile->impact.start == 26);
    CHECK(profile->dissipate.start == 42);
    REQUIRE(profile->wave);
    CHECK(profile->wave->start == 52);
    CHECK(profile->wave->count == 16);
    CHECK(battleWugongClip(*profile, BattleVfxPhase::Strike).start == profile->flight.start);
    CHECK_FALSE(profile->link);
    std::string linked(kSampleWugongJson);
    linked.insert(linked.find("\"wave\""), R"("link": {"start": 68, "count": 1},)");
    CHECK_FALSE(parseBattleVfxProfile(VFX_GO_STONES, linked, 68));
    const auto chain = parseBattleVfxProfile(VFX_GO_STONES, linked, 69);
    REQUIRE(chain);
    REQUIRE(chain->link);
    CHECK(chain->link->start == 68);
    linked.insert(linked.find("\"wave\""), R"("spark": {"start": 69, "count": 1},)");
    CHECK_FALSE(parseBattleVfxProfile(VFX_GO_STONES, linked, 69));
    const auto withSpark = parseBattleVfxProfile(VFX_GO_STONES, linked, 70);
    REQUIRE(withSpark);
    REQUIRE(withSpark->spark);
    CHECK(withSpark->spark->start == 69);
    CHECK(std::abs(battleWugongBodyLength(*profile) - 148.0f * 0.54f) < 0.01f);

    CHECK_FALSE(parseBattleVfxProfile(241, "{}"));
    CHECK_FALSE(parseBattleVfxProfile(241, ""));
    // Reject out-of-range clip bounds when frameCount is provided.
    CHECK(parseBattleVfxProfile(241, kSampleWugongJson, 68).has_value());
    CHECK_FALSE(parseBattleVfxProfile(241, kSampleWugongJson, 67).has_value());

    const auto sig = parseBattleVfxProfile(VFX_QI_PROJECTILE, kSignatureWithStrikeJson, 52);
    REQUIRE(sig);
    CHECK(sig->signature);
    CHECK(battleWugongClip(*sig, BattleVfxPhase::Impact).start == 16);
    CHECK(battleWugongClip(*sig, BattleVfxPhase::Strike).start == 36);
    CHECK(battleWugongClip(*sig, BattleVfxPhase::Strike).count == 16);

    const auto common = parseBattleCommonVfxPackage(kSampleCommonJson, 388);
    REQUIRE(common);
    CHECK(common->clips[static_cast<size_t>(BattleCommonVfx::Block)].start == 0);
    CHECK(common->clips[static_cast<size_t>(BattleCommonVfx::Block)].count == 18);
    CHECK(common->clips[static_cast<size_t>(BattleCommonVfx::PoisonSpread)].count == 18);
    CHECK(common->clips[static_cast<size_t>(BattleCommonVfx::DefaultWave)].start == 372);
    CHECK(common->clips[static_cast<size_t>(BattleCommonVfx::DefaultWave)].count == 16);
    CHECK_FALSE(parseBattleCommonVfxPackage(kSampleCommonJson, 387));
    CHECK_FALSE(parseBattleCommonVfxPackage("{}"));
}

TEST_CASE("Runtime metadata reader loads and caches wugong and common packages on demand", "[battle][vfx]")
{
    ScopedVfxCatalogReset guard;
    int reads = 0;
    setBattleVfxMetadataReader([&](std::string_view groupPath) -> BattleVfxMetadata {
        ++reads;
        if (groupPath == BattleCommonVfxGroup) return {std::string(kSampleCommonJson), 388};
        if (groupPath == "battle_vfx/297") return {std::string(kSampleWugongJson), 68};
        return {};
    });

    const auto shield = battleWugongVfxProfile(VFX_SHIELD_BLAST);
    REQUIRE(shield);
    CHECK(shield->id == VFX_SHIELD_BLAST);
    CHECK(reads == 1);

    // Second lookup hits cache without reading again.
    CHECK(battleWugongVfxProfile(VFX_SHIELD_BLAST).has_value());
    CHECK(reads == 1);

    // Missing packages are read once per catalog lifetime.
    CHECK_FALSE(battleWugongVfxProfile(999));
    CHECK(reads == 2);
    CHECK_FALSE(battleWugongVfxProfile(999));

    const auto wave = battleCommonVfxClip(BattleCommonVfx::DefaultWave);
    CHECK(wave.start == 372);
    CHECK(wave.count == 16);
    CHECK(reads == 3);
}

TEST_CASE("Repaired VFX metadata replaces cached misses when its group is refreshed", "[battle][vfx]")
{
    ScopedVfxCatalogReset guard;
    bool repaired = false;
    setBattleVfxMetadataReader([&](std::string_view group) -> BattleVfxMetadata {
        if (!repaired) return {};
        if (group == BattleCommonVfxGroup) return {std::string(kSampleCommonJson), 388};
        return {std::string(kSampleWugongJson), 68};
    });
    CHECK_FALSE(battleWugongVfxProfile(241));
    CHECK(battleCommonVfxClip(BattleCommonVfx::DefaultWave).count == 0);
    repaired = true;
    CHECK_FALSE(battleWugongVfxProfile(241));
    invalidateBattleVfxGroup(battleVfxGroupPath(241));
    CHECK(battleWugongVfxProfile(241).has_value());
    CHECK(battleCommonVfxClip(BattleCommonVfx::DefaultWave).count == 0);
    invalidateBattleVfxGroup(BattleCommonVfxGroup);
    CHECK(battleCommonVfxClip(BattleCommonVfx::DefaultWave).count == 16);
}

TEST_CASE("Preloading uses numeric battle VFX packages directly", "[battle][vfx]")
{
    std::set<std::string> groups;
    collectBattleVfxGroups(groups, -1);
    CHECK(groups.empty());

    collectBattleVfxGroups(groups, VFX_QI_PROJECTILE);
    collectBattleVfxGroups(groups, VFX_SHIELD_BLAST);
    collectBattleVfxGroups(groups, VFX_FIVE_WHEEL);
    collectBattleVfxGroups(groups, 390);
    CHECK(groups == std::set<std::string>{
        "battle_vfx/221", "battle_vfx/297", "battle_vfx/390", "battle_vfx/621"});
}

TEST_CASE("mapBattleWugongVisuals resolves HitSoundID at the GUI boundary", "[battle][vfx]")
{
    ChessGameContentData data;
    ChessMagicDefinition magic;
    magic.ID = 130;
    magic.Name = "寧式劍訣";
    magic.BattleVisualEffectID = 305;
    magic.HitSoundID = 35;
    data.magics.emplace(magic.ID, magic);
    ChessGameContent content(std::move(data));

    BattlePresentationFrame frame;
    BattleVisualEvent hit;
    hit.type = BattleVisualEventType::ProjectileHit;
    hit.skillId = 130;
    hit.visualEffectId = 305;
    hit.impactEffectSoundId = 305;
    frame.visualEvents.push_back(hit);

    mapBattleWugongVisuals(frame, content);
    CHECK(frame.visualEvents.front().visualEffectId == 305);
    CHECK(frame.visualEvents.front().impactEffectSoundId == 35);
}

TEST_CASE("Siphon stars leave the hit location and spiral back to the cast origin", "[battle][vfx][siphon]")
{
    BattleAttackEffect impact;
    impact.TravelOrigin = {140, 220, 3};
    impact.Pos = {340, 220, 25};
    impact.TotalFrame = 14;
    impact.UltimateCast = true;
    const Pointf height{0, 0, BattleQiHeight};
    CHECK((battleTransferPath(impact).at(1) - impact.Pos - height).norm() == 0);
    impact.Frame = 6;
    const auto halfway = battleTransferPath(impact).at(1) - impact.TravelOrigin;
    CHECK(halfway.norm() < 200);
    CHECK(halfway.y > 0);
    CHECK(halfway.z == BattleQiHeight + 11 + 15);
    impact.Frame = 12;
    CHECK((battleTransferPath(impact).at(1) - impact.TravelOrigin - height).norm() == 0);
}

TEST_CASE("Transfer trails arc between units, loop overhead for self-transfers, and carry a moving light",
    "[battle][vfx][siphon][transfer]")
{
    const Pointf origin{140, 220}, target{340, 220}, height{0, 0, BattleQiHeight};
    CHECK((battleTransferPosition(origin, target, 0) - origin - height).norm() == 0);
    CHECK((battleTransferPosition(origin, target, 1) - target - height).norm() == 0);
    const auto mid = battleTransferPosition(origin, target, .5f, 88.f);
    CHECK(mid.z > BattleQiHeight + 20.f);

    CHECK((battleTransferPosition(origin, origin, 0) - origin - height).norm() == 0);
    CHECK((battleTransferPosition(origin, origin, 1) - origin - height).norm() < .001f);
    const auto soloApex = battleTransferPosition(origin, origin, .5f);
    CHECK((soloApex - origin - height).norm() > 40.f);
    CHECK(soloApex.z > BattleQiHeight + 50.f);

    BattleAttackEffect trail;
    trail.TransferTrail = true;
    trail.WugongPhase = BattleVfxPhase::Impact;
    trail.TravelOrigin = origin;
    trail.TravelTarget = target;
    trail.TotalFrame = 16;
    trail.Frame = 7;
    std::vector<BattleFogLight> lights;
    appendBattleAttackLights(lights, trail, origin);
    REQUIRE(lights.size() == 1);
    const auto expectedPos = battleTransferPosition(origin, target, 7.f / 14.f);
    CHECK((lights.front().position - expectedPos).norm() < .001f);
    CHECK(lights.front().strength > 0.f);

    trail.UltimateCast = true;
    trail.TravelOrigin.z = 40.f;
    lights.clear();
    appendBattleAttackLights(lights, trail, origin);
    REQUIRE(lights.size() == 1);
    CHECK((lights.front().position - battleTransferPath(trail).at(1)).norm() < .001f);
    CHECK(lights.front().position.z == BattleQiHeight + 20 + 22);
}

TEST_CASE("The siphon ribbon bends with its projected path and ends at the spark", "[battle][vfx][siphon]")
{
    const BattleTransferPath path{{340, 220}, {140, 220}, .77f, .35f, 1.f, false};
    const auto sample = [&](float u) -> std::optional<BattleVfxProjection> {
        const auto p = path.at(u);
        return BattleVfxProjection{{p.x, p.y * .5f - p.z}};
    };
    BattleSceneRenderMath::ConductionMesh mesh;
    REQUIRE(mesh.buildRibbon(sample, {5, 7}, {512, 96}, 28, 255, {.curved = true}));
    CHECK((mesh.tip.anchor - sample(1)->anchor).norm() < .001f);
    CHECK(mesh.source.front().x == 5);
    CHECK(mesh.source.back().x == 517);
    CHECK(mesh.source.back().y == 103);
    for (int i = 1; i < mesh.Steps; ++i)
    {
        const auto a = mesh.destination[2 * i], b = mesh.destination[2 * i + 1];
        const auto at = [&](int row) { return sample(float(row) / mesh.Steps)->anchor; };
        const auto tangent = at(i + 1) - at(i - 1);
        CHECK((Pointf{a.x + b.x, a.y + b.y} * .5f - at(i)).norm() < .001f);
        CHECK(std::abs((b.x - a.x) * tangent.x + (b.y - a.y) * tangent.y) < .005f);
    }
}

TEST_CASE("Painted rings follow traveled distance, independently of the fan clock", "[battle][vfx][wave]")
{
    auto json = std::string(kSampleWugongJson);
    json.insert(1, R"("ring":{"width":65.25,"turns":-0.25,"cycles":2},)");
    BattleAttackEffect e;
    e.WugongVfx = parseBattleVfxProfile(1, json, 68);
    REQUIRE(e.WugongVfx);
    REQUIRE(e.WugongVfx->ring);
    const auto& clip = *e.WugongVfx->wave;
    e.TravelOrigin = {20, 30};
    e.TravelTarget = {20, 430};
    e.Frame = 19;
    e.AttackForm = BattleAttackForm::Ring;
    const auto first = battleWaveSample(e, clip, 100);
    CHECK(first.width == 65.25f);
    CHECK(first.frame == 8);
    CHECK(first.progress == .25f);
    CHECK(first.rotation == std::numbers::pi_v<float> / 8);
    CHECK(battleWaveSample(e, clip, 200).frame == 0);
    // Instant area attacks animate through the same material at full reach.
    const auto pulse = battleWaveSample(e, clip, 400, .25f);
    CHECK(pulse.frame == first.frame);
    CHECK(pulse.rotation == first.rotation);
    CHECK(pulse.progress == .25f);
    e.WugongVfx->ring->turns = .25f;
    CHECK(battleWaveSample(e, clip, 100).rotation == -first.rotation);
    e.AttackForm = BattleAttackForm::Fan;
    const auto fan = battleWaveSample(e, clip, 100);
    CHECK(fan.width == 28 * battleFormVfxScale(e.AttackForm));
    CHECK(fan.frame == 3);
    CHECK(fan.rotation == 0);
    e.AttackForm = BattleAttackForm::Ring;
    e.WugongVfx->ring.reset();
    const auto sweep = battleWaveSample(e, clip, 400, .5f);
    CHECK(sweep.frame == 8);
    CHECK(sweep.progress == .5f);
    CHECK(sweep.rotation == -.3f * std::numbers::pi_v<float>);
    CHECK(battleWaveSample(e, clip, 400).rotation == 0);
    CHECK(battleWaveSample(e, clip, 400, 1.f).frame == 15);

    for (const auto field : {R"("ring":{"width":0},)", R"("ring":{"width":40,"cycles":0},)",
                             R"("chainImpactFrames":10,)"})
        CHECK_FALSE(parseBattleVfxProfile(1, std::string(kSampleWugongJson).insert(1, field)));
    CHECK_FALSE(parseBattleVfxProfile(1, std::string(kSignatureWithStrikeJson).insert(1, R"("ring":{"width":40},)")));
    json.insert(1, R"("chainImpactFrames":9,)");
    json.insert(json.find("\"wave\""), R"("link":{"start":68,"count":12},)");
    const auto chain = parseBattleVfxProfile(1, json, 80);
    REQUIRE(chain);
    CHECK(chain->chainImpactFrames == 9);
    json.insert(json.find("\"link\""), R"("chainImpact":{"start":80,"count":16},)");
    CHECK_FALSE(parseBattleVfxProfile(1, json, 95));
    const auto shared = parseBattleVfxProfile(1, json, 96);
    REQUIRE(shared);
    REQUIRE(shared->chainImpact);
    CHECK(shared->chainImpact->start == 80);
    CHECK(shared->impact.start == 26);
}

TEST_CASE("Rendered wave front follows the same radial and fan contact geometry", "[battle][vfx][wave]")
{
    const Pointf origin{140, 220};
    const float fanSlope = 0.5f;
    for (const auto style : {BattleAttackForm::Fan, BattleAttackForm::Ring})
        for (const Pointf direction : {Pointf{1, 0}, Pointf{0, 1}, Pointf{-1, 0}, Pointf{0, -1}})
            for (int i = 0; i <= 24; ++i)
            {
                const auto point = battleWaveFrontPoint(style, origin, direction, 180, i / 24.0f, fanSlope);
                CHECK(battleWaveContacts(style, origin, direction, 175, 185, .01f, point, fanSlope));
                CHECK_FALSE(battleWaveContacts(style, origin, direction, 100, 120, 1, point, fanSlope));
            }
    CHECK_FALSE(battleWaveContacts(BattleAttackForm::Fan, origin, {1, 0}, 175, 185, 1,
        origin + Pointf{-180, 0}, fanSlope));
    CHECK_FALSE(battleWaveContacts(BattleAttackForm::Fan, origin, {1, 0}, 175, 185, 1,
        origin + Pointf{140, 110}, fanSlope));
}

TEST_CASE("A chain bolt carries its light into a single handoff then leaves a fading trace", "[battle][vfx]")
{
    BattleAttackEffect link;
    link.AttackForm = BattleAttackForm::Chain;
    link.TotalFrame = BattleChainTravelFrames + BattleConductionFadeFrames;
    link.VisualEffectId = VFX_GO_STONES;
    link.VisualAttackId = 2;
    link.TravelOrigin = {40, 50};
    link.TravelTarget = {230, 80};
    const BattleVfxProjector project = [](Pointf p, Pointf) {
        return BattleVfxProjection{{p.x, p.y * .5f - p.z}, 0, 1};
    };
    BattleSceneRenderMath::ConductionMesh mesh;
    link.Pos = link.TravelOrigin;
    CHECK(battleConductionPath(link).head == 0);
    link.ImpactPosition = link.TravelTarget;
    for (link.Frame = 1; link.Frame < link.TotalFrame; ++link.Frame)
    {
        CAPTURE(link.Frame);
        const float progress = std::min(1.f, float(link.Frame) / BattleChainTravelFrames);
        link.Pos = link.TravelOrigin + (link.TravelTarget - link.TravelOrigin) * progress;
        if (progress == 1) link.ImpactFrames = BattleImpactLightFrames - (link.Frame - BattleChainTravelFrames);
        const auto path = battleConductionPath(link);
        CHECK(path.tail < path.head);
        CHECK(std::abs(path.head - progress) < .001f);
        std::vector<BattleFogLight> lights;
        appendBattleAttackLights(lights, link, link.Pos);
        if (link.Frame < BattleChainTravelFrames + 3)
        {
            REQUIRE(lights.size() == 1);
            CHECK((lights.front().position - path.at(path.head)).norm() < .01f);
        }
        else
        {
            CHECK(lights.empty());
        }
        CHECK((path.tail > 0) == (link.Frame > BattleChainTravelFrames));
        REQUIRE(mesh.build(path, project, {12, 20}, {192, 40}, 28, 255));
        const auto tip = project(path.at(path.head), {})->anchor;
        const int anchor = mesh.Steps * 2;
        const auto a = mesh.destination[anchor], b = mesh.destination[anchor + 1];
        CHECK((Pointf{a.x + b.x, a.y + b.y} * .5f - tip).norm() < .01f);
        CHECK(mesh.source[anchor].x == 204);
        CHECK(mesh.source.back().x == 204);
        CHECK(mesh.source.back().y == 60);
        CHECK(std::abs(mesh.source.front().x - (12 + 192 * path.tail)) < .01f);
        CHECK(mesh.colors.front().a == 0);
        CHECK(mesh.colors[anchor].a == 255);
    }

    link.Frame = BattleChainTravelFrames;
    link.VisualAttackId++;
    link.ImpactFrames = BattleImpactLightFrames;
    link.HasLaunchPose = true;
    link.LaunchMuzzle = {68, 50};
    const auto instant = battleConductionPath(link);
    CHECK(instant.head == 1);
    CHECK(instant.from.x == link.LaunchMuzzle.x);
    CHECK(instant.from.z == BattleQiHeight);
    const BattleVfxProjector clipped = [](Pointf p, Pointf) -> std::optional<BattleVfxProjection> {
        if (p.x > 110 && p.x < 170) return {};
        return BattleVfxProjection{p};
    };
    REQUIRE(mesh.build(instant, project, {}, {192, 40}, 28, 255));
    CHECK(mesh.source.back().y == 0);
    CHECK_FALSE(mesh.build(instant, clipped, {}, {192, 40}, 28, 255));
    link.HasLaunchPose = false;
    link.ImpactPosition = link.TravelTarget = link.TravelOrigin;
    CHECK_FALSE(mesh.build(battleConductionPath(link), project, {}, {192, 40}, 28, 255));
}

TEST_CASE("Double speed preserves landed strokes on either spawn step without slowing combat cues", "[battle][vfx]")
{
    for (bool secondStepSpawn : {false, true})
    {
        CAPTURE(secondStepSpawn);
        BattleAttackEffect link;
        link.AttackForm = BattleAttackForm::Chain;
        link.TotalFrame = BattleConductionFadeFrames;
        link.ImpactFrames = BattleImpactLightFrames;
        BattleAttackEffect strike;
        strike.WugongPhase = BattleVfxPhase::Strike;
        strike.AttackForm = BattleAttackForm::Melee;
        strike.TotalFrame = BattleMeleeStrikeFrames;
        strike.SourceUnitId = 0;
        strike.RenderDirection = {-1, 0};
        strike.ImpactPosition = {-72, 0};
        strike.ImpactFrames = BattleMeleeStrikeFrames;
        strike.WugongVfx.emplace();
        BattleAttackEffect flight;
        flight.TotalFrame = 24;
        std::deque effects{link, strike, flight};
        if (!secondStepSpawn) advanceBattlePresentationEffects(effects, true, true);
        int links{}, strikes{}, completeLinks{}, trails{};
        int lastTrailAlpha = 255;
        for (int tick = 0; tick < 11; ++tick)
        {
            const int age = tick * 2 + !secondStepSpawn;
            CHECK(effects.back().Frame == age);
            for (const auto& e : effects)
            {
                if (e.AttackForm == BattleAttackForm::Chain)
                {
                    ++links;
                    completeLinks += e.Frame < 2;
                    CHECK(e.Frame == age);
                    CHECK(e.ImpactFrames == BattleImpactLightFrames - age);
                }
                if (e.WugongPhase == BattleVfxPhase::Strike)
                {
                    ++strikes;
                    if (age <= 4) CHECK(e.Frame == age);
                    const auto samples = battleAttackSpriteSamples(e, e.Pos);
                    CHECK(samples.back().position.x == -72);
                    CHECK(samples.back().alpha > 0);
                    CHECK(samples.back().frameLag == 0);
                    REQUIRE(samples.size() <= 2);
                    if (samples.size() == 2)
                    {
                        const auto& trail = samples.front();
                        ++trails;
                        CHECK(trail.trail);
                        CHECK(trail.position.x > -72);
                        CHECK(trail.position.x < 0);
                        CHECK(trail.direction.x == -1);
                        CHECK(trail.frameLag == 2);
                        CHECK(e.Frame >= trail.frameLag);
                        CHECK(trail.alpha < lastTrailAlpha);
                        CHECK(trail.alpha < samples.back().alpha);
                        lastTrailAlpha = trail.alpha;
                    }
                }
            }
            advanceBattlePresentationEffects(effects, true);
            advanceBattlePresentationEffects(effects, true, true);
        }
        CHECK(completeLinks == 1);
        CHECK(links == BattleConductionFadeFrames / 2);
        CHECK(strikes == 9);
        CHECK(trails == 6);
        CHECK(effects.size() == 1);
    }
}

TEST_CASE("A long melee action has one short, pause-synchronous strike", "[battle][vfx]")
{
    BattleAttackEffect strike;
    strike.AttackForm = BattleAttackForm::Melee;
    strike.WugongPhase = BattleVfxPhase::Strike;
    strike.TotalFrame = 30;
    strike.Frame = BattleMeleeStrikeFrames - 1;
    std::deque effects{strike};
    advanceBattlePresentationEffects(effects, false);
    CHECK(battleAttackRenderAlpha(effects.front()) > 0);
    advanceBattlePresentationEffects(effects, true);
    REQUIRE(effects.size() == 1);
    CHECK(battleAttackRenderAlpha(effects.front()) == 0);
    std::vector<BattleFogLight> lights;
    appendBattleAttackLights(lights, effects.front(), {});
    CHECK(lights.empty());
}

TEST_CASE("Ice remains anchored at release and only shatters on expiry", "[battle][vfx][synergy]")
{
    BattleStatusVfx vfx;
    std::array units{BattleStatusVfxUnit{.unitId = 1}};
    vfx.synchronize(0, units, {}, {});
    CHECK_FALSE(vfx.frost(1));
    units[0].ice = BattleFrost{{40, 60}, 22};
    vfx.synchronize(1, units, {}, {});
    REQUIRE(vfx.frost(1));
    CHECK(vfx.frost(1)->released == -1);
    CHECK(vfx.sprites(1).empty());
    units[0].ice.reset();
    SECTION("Healing or cleansing melts the previous cluster without a wave")
    {
        vfx.synchronize(2, units, {}, {});
        REQUIRE(vfx.frost(1));
        CHECK(vfx.frost(1)->origin.x == 40);
        CHECK_FALSE(vfx.frost(1)->shattered);
        vfx.advanceTo(2 + BattleFrost::MeltFrames);
        CHECK_FALSE(vfx.frost(1));
    }
    SECTION("Natural expiry uses the resolved position and simulation clock")
    {
        const std::array events{BattleVisualEvent{.type = BattleVisualEventType::FrostBreak,
            .targetUnitId = 1, .position = {41, 60}, .frostSpreadRadius = 95}};
        vfx.synchronize(2, units, {}, events);
        vfx.synchronize(2, units, {}, events);
        REQUIRE(vfx.frost(1));
        CHECK(vfx.frost(1)->origin.x == 41);
        CHECK(vfx.frost(1)->shattered);
        CHECK(vfx.frost(1)->released == 0);
        CHECK(vfx.frost(1)->spreadRadius == 95);
        vfx.advanceTo(2 + BattleFrost::BreakFrames - 1);
        REQUIRE(vfx.frost(1));
        CHECK(vfx.frost(1)->released == BattleFrost::BreakFrames - 1);
        vfx.advanceTo(2 + BattleFrost::BreakFrames);
        CHECK_FALSE(vfx.frost(1));
    }
    SECTION("Death clears ice without playing a release")
    {
        units[0].alive = false;
        vfx.synchronize(2, units, {}, {});
        CHECK_FALSE(vfx.frost(1));
    }
}

TEST_CASE("Status cues freeze with simulation frames and expire after real removal", "[battle][vfx]")
{
    BattleStatusVfx vfx;
    BattleStatusVfxUnit unit;
    unit.unitId = 0;
    auto units = std::array{unit};
    vfx.synchronize(0, units, {}, {});
    CHECK(vfx.sprites(0).empty());
    units[0].marks[static_cast<size_t>(BattleStatusKind::Poison)] = 3;
    vfx.synchronize(1, units, {}, {});
    const auto applied = vfx.sprites(0);
    REQUIRE_FALSE(applied.empty());
    vfx.synchronize(1, units, {}, {});
    CHECK(vfx.sprites(0).size() == applied.size());
    units[0].marks.fill(0);
    vfx.synchronize(30, units, {}, {});
    CHECK_FALSE(vfx.sprites(0).empty());
    vfx.synchronize(54, units, {}, {});
    CHECK(vfx.sprites(0).empty());
}

TEST_CASE("Poison tick and healing cues use settled event metadata without inventing damage", "[battle][vfx]")
{
    BattleStatusVfx vfx;
    BattleStatusVfxUnit unit;
    unit.unitId = 0;
    const auto units = std::array{unit};
    vfx.synchronize(0, units, {}, {});
    BattleLogEvent damage;
    damage.type = BattleLogEventType::Damage;
    damage.targetUnitId = 0;
    damage.amount = 12;
    auto logs = std::array{damage};
    vfx.synchronize(1, units, logs, {});
    CHECK(vfx.sprites(0).empty());
    logs[0].damageKind = BattleDamageKind::Poison;
    vfx.synchronize(2, units, logs, {});
    const auto poison = vfx.sprites(0);
    REQUIRE_FALSE(poison.empty());
    logs[0].type = BattleLogEventType::Heal;
    logs[0].statusId = BattleStatusSemanticId::None;
    vfx.synchronize(3, units, logs, {});
    REQUIRE(vfx.sprites(0).size() == 2);
    CHECK(vfx.sprites(0).back().clip == BattleCommonVfx::CueHeal);
    CHECK(vfx.sprites(0).back().alpha == 1);
    auto dead = units;
    dead[0].alive = false;
    vfx.synchronize(4, dead, logs, {});
    CHECK(vfx.sprites(0).empty());
}

TEST_CASE("Dense statuses coalesce by channel and keep treatment independent", "[battle][vfx]")
{
    BattleStatusVfx vfx;
    std::array<BattleStatusVfxUnit, 1> units;
    units[0].unitId = 0;
    vfx.synchronize(0, units, {}, {});
    units[0].marks.fill(5);
    units[0].shield = 200;
    vfx.synchronize(1, units, {}, {});
    const auto sprites = vfx.sprites(0);
    REQUIRE(sprites.size() == 1);
    for (const auto& sprite : sprites)
    {
        CHECK(sprite.scale <= 1.2f);
        CHECK(sprite.alpha == 1);
    }
    vfx.synchronize(30, units, {}, {});
    CHECK(vfx.sprites(0).empty());
}

TEST_CASE("A timed status cue keeps its calibrated movement at different durations", "[battle][vfx]")
{
    const auto start = BattleStatusVfx::pulseSprite(BattleCommonVfx::CueHeal, 0);
    const auto middle = BattleStatusVfx::pulseSprite(BattleCommonVfx::CueHeal, start.durationFrames / 2);
    const auto extended = BattleStatusVfx::pulseSprite(BattleCommonVfx::CueHeal, start.durationFrames, start.durationFrames * 2);
    CHECK(middle.offset.y < start.offset.y);
    CHECK(extended.offset.y == middle.offset.y);
    CHECK(extended.scale == middle.scale);
    CHECK(extended.alpha == middle.alpha);
    const auto end = BattleStatusVfx::pulseSprite(BattleCommonVfx::CuePositive, 30, 31);
    CHECK(end.alpha == .25f);
    CHECK(end.durationFrames == 31);
}

TEST_CASE("A dense status burst shows one priority cue plus healing and repeat ticks leave a quiet interval", "[battle][vfx]")
{
    BattleStatusVfx vfx;
    std::array<BattleStatusVfxUnit, 1> units;
    units[0].unitId = 0;
    vfx.synchronize(0, units, {}, {});
    units[0].marks.fill(3);
    units[0].shield = 100;
    BattleLogEvent heal;
    heal.type = BattleLogEventType::Heal;
    heal.targetUnitId = 0;
    heal.amount = 20;
    auto mana = heal;
    mana.resourceId = BattleResourceSemanticId::MagicPoints;
    vfx.synchronize(1, units, std::array{heal, mana}, {});
    const auto sprites = vfx.sprites(0);
    REQUIRE(sprites.size() == 2);
    CHECK(sprites.back().clip == BattleCommonVfx::CueHeal);
    CHECK(sprites.back().alpha == 1);

    vfx.clear();
    vfx.synchronize(0, units, {}, {});
    BattleLogEvent tick;
    tick.type = BattleLogEventType::Damage;
    tick.targetUnitId = 0;
    tick.amount = 2;
    tick.damageKind = BattleDamageKind::Poison;
    vfx.synchronize(1, units, std::array{tick}, {});
    REQUIRE(vfx.sprites(0).size() == 1);
    vfx.synchronize(10, units, std::array{tick}, {});
    CHECK(vfx.sprites(0).empty());
    vfx.synchronize(34, units, std::array{tick}, {});
    CHECK(vfx.sprites(0).size() == 1);
}
