#include "SwarmAssets.h"

#include "Audio.h"
#include "BattleSceneRenderCommon.h"
#include "BattleSceneRenderMath.h"
#include "SwarmCatalog.h"
#include "ScenePreloader.h"
#include "TextureManager.h"

#include <algorithm>
#include <cassert>
#include <format>
#include <set>
#include <sstream>

namespace KysChess::Swarm
{
namespace
{
using Pack = BiomeKitPack;
using Sprite = BiomeKitSpriteRef;
using ScenePreloader::LoadPolicy;
using ScenePreloader::LoadQueue;
namespace Hub = ChessHubKitSprite;
namespace Nature = NatureKitSprite;
namespace Snow = SnowKitSprite;
namespace Palace = PalaceKitSprite;
namespace SectArt = SectKitSprite;

void selectFrames(std::set<int>& frames, const BattleVfxClip& clip)
{
    for (int i = 0; i < clip.count; ++i) frames.insert(clip.start + i);
}

constexpr Sprite hub(int i) { return {Pack::ChessHubs, i}; }
constexpr Sprite nature(int i) { return {Pack::SharedNature, i}; }
constexpr Sprite snow(int i) { return {Pack::SnowMountain, i}; }
constexpr Sprite palace(int i) { return {Pack::PalaceEstate, i}; }
constexpr Sprite sect(int i) { return {Pack::MountainSect, i}; }

constexpr Table<Stage, Theme> Themes{{
    {BiomeThemeOverride::SpringBamboo, nature(Nature::kBambooMossBase),
        {nature(Nature::kTreeBambooArch), nature(Nature::kTreeBambooCrossFlip),
            nature(Nature::kTreeBamboo), nature(Nature::kBoulderGrey)},
        {nature(Nature::kUnderstoryBase), nature(Nature::kUnderstoryBase + 1),
            nature(Nature::kUnderstoryBase + 3), nature(Nature::kDecalSteppingStones)},
        {141, 204, 196, 255}, {239, 246, 166, 175}, nature(Nature::kGroundDirtBase), {166, 189, 156, 195},
        {nature(Nature::kBambooGateLeft), nature(Nature::kBambooGateRight), nature(Nature::kTreeBambooBush)}},
    {BiomeThemeOverride::PeachValley, nature(Nature::kGroundGrassBase),
        {hub(Hub::kPeachTree), hub(Hub::kPalePeachTree), hub(Hub::kGardenLamp), nature(Nature::kTaihuRock)},
        {nature(Nature::kWildflowers), nature(Nature::kDecalDaisies),
            nature(Nature::kWildflowersFlip), nature(Nature::kTallGrass)},
        {186, 172, 165, 255}, {255, 179, 205, 249}, hub(Hub::kPeachPaving), {255, 228, 217, 255},
        {hub(Hub::kGardenLamp), hub(Hub::kPalePeachTree), hub(Hub::kMoonGate)}},
    {BiomeThemeOverride::SongshanAutumn, sect(SectArt::kGroundGraniteRidgeBase),
        {sect(SectArt::kTreeGinkgo), sect(SectArt::kTreeGinkgoFlip), sect(SectArt::kBronzeCauldron), nature(Nature::kTreeMaple)},
        {nature(Nature::kDecalFallenLeaves), nature(Nature::kDecalFallenLeaves),
            nature(Nature::kDecalPebbles), sect(SectArt::kTrainingDummy)},
        {204, 184, 168, 255}, {255, 187, 72, 196}, sect(SectArt::kGroundTempleStoneBase), {229, 195, 153, 239},
        {sect(SectArt::kWarBanner), sect(SectArt::kWarBannerFlip), hub(Hub::kSectGongStand)}},
    {BiomeThemeOverride::SnowPeak, snow(Snow::kGroundSnowBase),
        {snow(Snow::kTreeSpruceFlip), snow(Snow::kTreeSnowPine), snow(Snow::kTreeHemlock), snow(Snow::kBoulderLarge)},
        {snow(Snow::kBoulderSmall), snow(Snow::kBoulderMedium),
            nature(Nature::kDecalPebbles), nature(Nature::kDecalSteppingStonesFlip)},
        {163, 192, 221, 255}, {245, 251, 255, 222},
        {Pack::Riverside, RiversideKitSprite::kSnowTrackBase}, {179, 204, 237, 229},
        {snow(Snow::kTreeHemlockFlip), hub(Hub::kStarLamp), snow(Snow::kTreeSnowPineFlip)}},
    {BiomeThemeOverride::SanctumGauntlet, {Pack::MountainCave, CaveKitSprite::kGroundCaveFloorBase},
        {hub(Hub::kSanctumAltar), nature(Nature::kTaihuRock), sect(SectArt::kBronzeCauldron), hub(Hub::kStarPillar)},
        {palace(Palace::kBrazier), nature(Nature::kDecalPebbles), hub(Hub::kBeacon), nature(Nature::kBoulderBasin)},
        {233, 139, 119, 255}, {255, 138, 53, 227}, hub(Hub::kStarPaving), {225, 155, 161, 205},
        {hub(Hub::kBeacon), hub(Hub::kBeacon), hub(Hub::kArmillary)}},
    {BiomeThemeOverride::PalaceFinale, palace(Palace::kGroundCourtyardBase),
        {palace(Palace::kStoneLionSe), palace(Palace::kPillar), palace(Palace::kStoneLionSw), palace(Palace::kPineDwarf)},
        {palace(Palace::kLantern), palace(Palace::kBrazier), palace(Palace::kWeaponRackSe), palace(Palace::kWeaponRackSw)},
        {157, 167, 197, 255}, {255, 221, 148, 180}, palace(Palace::kGroundCarpetBase), {204, 172, 165, 255},
        {palace(Palace::kLantern), palace(Palace::kLantern), palace(Palace::kMarbleTable2x2)}},
    {BiomeThemeOverride::SongshanAutumn, nature(Nature::kGroundDirtBase),
        {nature(Nature::kBoulderGrey), sect(SectArt::kWarBanner), nature(Nature::kTreeMaple), sect(SectArt::kWarBannerFlip)},
        {nature(Nature::kDecalPebbles), palace(Palace::kBrazier), nature(Nature::kDecalFallenLeaves), nature(Nature::kTallGrass)},
        {223, 175, 133, 255}, {255, 208, 131, 200}, sect(SectArt::kGroundLoamBase), {223, 192, 151, 213},
        {palace(Palace::kWeaponRackSe), palace(Palace::kWeaponRackSw), hub(Hub::kSnowCampfire)}},
    {BiomeThemeOverride::JiangnanRiverside, sect(SectArt::kGroundBluestoneBase),
        {nature(Nature::kTreeCypress), sect(SectArt::kBronzeCauldron), sect(SectArt::kTreeGinkgoFlip), hub(Hub::kMoonPine)},
        {nature(Nature::kDecalFallenLeaves), sect(SectArt::kMeditationCushion),
            nature(Nature::kDecalFallenLeaves), sect(SectArt::kTrainingDummy)},
        {162, 187, 195, 255}, {250, 209, 141, 185}, sect(SectArt::kGroundTempleStoneBase), {247, 227, 189, 246},
        {palace(Palace::kStoneLionSe), palace(Palace::kStoneLionSw), hub(Hub::kSectGongStand)}},
}};

std::set<int> selectFighter(Fighter& fighter, TextureGroup* group)
{
    fighter.group = group;
    fighter.paired = !group->info_.fighterPairs.empty();
    fighter.complete = true;
    fighter.layout = BattleSceneRenderCommon::readBattleFightLayout(group);
    assert(fighter.layout.resolve(-1) >= 0);
    // Only stored facings need uploading. Reflect the UVs and pivot together on the GPU.
    std::set<int> selection;
    const int facings = fighter.paired ? 2 : 4;
    int start{};
    for (const int count : fighter.layout.counts)
    {
        for (int i = 0; i < count * facings; ++i) selection.insert(start + i);
        start += count * 4;
    }
    return selection;
}
}

Fighter::Pose Fighter::pose(Pointf facing, float phase, int requestedStyle) const
{
    const int action = complete ? layout.resolve(phase >= 0 ? requestedStyle : -1) : 0;
    const int count = layout.counts[action];
    const int frame = phase < 0 ? 0 : complete ? std::min(count - 1, int(phase * count)) : 1;
    if (!facing.x && !facing.y) facing = {1, 1};
    const bool flip = paired && realTowardsToFaceTowards(facing) >= Towards_LeftUp;
    if (flip) facing.x = std::max(.001f, -facing.x);
    const int pic = BattleSceneRenderMath::calRenderUnitPic(layout, facing, action, frame);
    return {group->group_[first + pic]->atGameScale(), flip, scale};
}

void Assets::menu(LoadQueue& queue, const Catalog& content)
{
    queue.addTextureGroup("操作圖示", "chess-preparation", LoadPolicy::Optional);
    queue.addTexture("群俠劫", "swarm", 0, LoadPolicy::Required);
    queue.addTextureGroup("秘境畫卷", "chess-stage-strips", LoadPolicy::Required);
    for (const auto& hero : content.heroes) queue.addTexture("俠客", "head", hero.head, LoadPolicy::Required);
    for (const auto& boss : content.bosses) queue.addTexture("夢主", "head", boss.head, LoadPolicy::Required);
    std::set<int> skills, items;
    for (int i = 0; i < id(Art::Count); ++i) skills.insert(content.move(Art(i)).IconID);
    for (int i = 0; i < id(InnerSkill::Count); ++i) skills.insert(content.inner(InnerSkill(i)).IconID);
    for (int i = 0; i < id(Counter::Count); ++i) skills.insert(content.counter(Counter(i)).IconID);
    for (const auto& entry : Relics) items.insert(content.item(entry.item).iconId);
    for (const auto& perk : Perks) items.insert(content.item(perk.icon).iconId);
    for (const auto& gear : Equipment) items.insert(content.item(gear.item).iconId);
    for (const auto& artifact : Artifacts) items.insert(content.item(artifact.icon).iconId);
    for (int i = 0; i < id(Trait::Count); ++i) skills.insert(content.traitSkill(Trait(i)).IconID);
    for (int icon : skills) queue.addTexture("武學與內功", "chess-magic-icons", icon, LoadPolicy::Required);
    for (int item : items) queue.addTexture("行裝與珍寶", "item", item, LoadPolicy::Required);
    queue.flushAtlas();
}

const Theme& Assets::theme() const { return Themes[id(stage_)]; }

TextureWarpper* Assets::sprite(BiomeKitSpriteRef ref) const
{
    return packs_.at(ref.pack)->group_[ref.spriteId];
}

TextureWarpper* Assets::world(WorldArt art, int offset) const
{
    return world_->group_[id(art) + offset];
}

TextureWarpper* Assets::effect(EffectArt art) const
{
    return effects_->group_[id(art)];
}

TextureWarpper* Assets::floor(Surface kind, int x, int y) const
{
    const int variant = (x & 3) + 4*(y & 3);
    if (kind >= Surface::StarStart) return sprite(hub(Hub::kStarChart + id(kind)-id(Surface::StarStart)));
    if (kind == Surface::Pond) return world(WorldArt::Water, (y & 3) + 4*(x & 3));
    if (kind == Surface::Slate) return world(WorldArt::Slate, (y & 7) + 8*(x & 7));
    if (kind == Surface::Marble) return sprite(palace(Palace::kGroundTerraceBase + variant));
    return sprite(sect((kind == Surface::Boards ? SectArt::kGroundWoodPlankBase : SectArt::kGroundTempleStoneBase) + variant));
}

BiomeKitSpriteRef Assets::wall(House house, int ports) const
{
    if (house == House::Palace || house == House::Library) return palace(Palace::kIntWallBase + ports);
    if (house == House::Tomb || house == House::Smithy) return sect(SectArt::kStoneHallWallBase + ports);
    if (house == House::Shrine || house == House::Pagoda || house == House::Stupa)
        return sect(SectArt::kShaolinWallBase + ports);
    return sect(SectArt::kWhiteWallBase + ports);
}

void Assets::prepare(LoadQueue& queue, const Catalog& content, Expedition expedition)
{
    queue.useCompactBattleArt();
    stage_ = expedition.stage;
    const auto& palette = theme();
    std::map<Pack, std::set<int>> required;
    for (int i = 0; i < int(tiles_.size()); ++i)
        required[palette.ground.pack].insert(remapPeriodicBiomeKitGround(palette.ground, i % 8, i / 8).spriteId);
    if (stage_ == Stage::Palace)
        for (int i = 0; i < 15; ++i) required[Pack::PalaceEstate].insert(Palace::kGroundCarpetBorderBase + i);
    for (int i = 0; i < int(pathTiles_.size()); ++i)
        required[palette.path.pack].insert(palette.path.spriteId + i);
    queue.addTextureGroup("武學狀態", "chess-status", LoadPolicy::Required);
    queue.addTextureGroup("靈氣與拾物", "swarm/effects", LoadPolicy::Required, {}, std::nullopt,
        [this](TextureGroup* group) {
            effects_ = group;
            std::set<int> frames;
            for (int i = 0; i < id(EffectArt::Count); ++i) frames.insert(i);
            return frames;
        });
    queue.addTextureGroup("江湖樓閣", "swarm/kit-world", LoadPolicy::Required, {}, std::nullopt,
        [this](TextureGroup* group) {
            world_ = group;
            std::istringstream codes(group->getFileContent("rims.txt"));
            int code{}, offset{};
            while (codes >> code) edges_[code] = world(WorldArt::Rim, offset++);
            std::set<int> ids;
            for (int i = 0; i < id(WorldArt::Count); ++i) ids.insert(i);
            return ids;
        });
    for (int i = 0; i < 16; ++i)
    {
        for (int start : {SectArt::kGroundWoodPlankBase, SectArt::kGroundTempleStoneBase,
            SectArt::kShaolinWallBase, SectArt::kWhiteWallBase, SectArt::kStoneHallWallBase, SectArt::kWoodFenceBase})
            required[Pack::MountainSect].insert(start+i);
        required[Pack::PalaceEstate].insert(Palace::kIntWallBase+i);
        required[Pack::PalaceEstate].insert(Palace::kBalustradeBase+i);
        required[Pack::PalaceEstate].insert(Palace::kGroundTerraceBase+i);
    }
    for (int i = 0; i < 64; ++i) required[Pack::ChessHubs].insert(Hub::kStarChart+i);
    for (int i : {SectArt::kWarBanner, SectArt::kWarBannerFlip, SectArt::kBronzeCauldron,
        SectArt::kMeditationCushion, SectArt::kCottageBed, SectArt::kCottageWaterVat,
        SectArt::kCottageCabinetClosed, SectArt::kCeladonBambooVase, SectArt::kStoneGoTable, SectArt::kStoneStool})
        required[Pack::MountainSect].insert(i);
    for (int i : {Palace::kBookshelfSe, Palace::kBookshelfSw, Palace::kBonsaiStand, Palace::kDeskSw,
        Palace::kArmchairSe, Palace::kBrazier, Palace::kStoneLionSe, Palace::kStoneLionSw, Palace::kFloorLamp})
        required[Pack::PalaceEstate].insert(i);
    required[Pack::ChessHubs].insert(Hub::kForgeAnvil);
    required[Pack::ChessHubs].insert(Hub::kDivineStall);
    required[Pack::ChessHubs].insert(Hub::kStarPillar);
    for (auto ref : palette.obstacles) required[ref.pack].insert(ref.spriteId);
    for (auto ref : palette.decorations) required[ref.pack].insert(ref.spriteId);
    for (auto ref : palette.accents) required[ref.pack].insert(ref.spriteId);
    for (const auto& [pack, sprites] : required)
        queue.addTextureGroup("秘境山水", biomeKitTextureGroup(pack), LoadPolicy::Required, {}, sprites);

    const int hero = content.heroes[id(expedition.hero)].fighter;
    const int boss = content.bosses[id(stage_)].fighter;
    if (HiddenFights[id(stage_)].available(expedition))
        queue.addTexture("江湖故人", "head", content.hiddenBosses[id(stage_)].head, LoadPolicy::Required);
    for (const auto sect : Territories[id(stage_)].factions())
    {
        const auto& info = content.garrisons[id(sect)];
        queue.addTexture("精銳", "head", info.elite.head, LoadPolicy::Required);
        queue.addTexture("強敵", "head", info.champion.head, LoadPolicy::Required);
    }
    fighters_.resize(std::ranges::max(content.cast, {}, &Appearance::fighter).fighter + 1);
    // One request for the calibrated cast. The active hero and boss need their complete animation strips.
    queue.addTextureGroup("墨影身法", "fight/swarm", LoadPolicy::Required, {}, std::nullopt,
        [this, hero, boss](TextureGroup* group) {
            std::istringstream input(group->getFileContent("cast.txt"));
            std::set<int> frames;
            int bank, first, facings, left, right;
            float scale;
            while (input >> bank >> first >> facings >> scale >> left >> right)
            {
                if (bank >= int(fighters_.size())) continue;
                auto& fighter = fighters_[bank];
                if (bank != hero && bank != boss)
                {
                    fighter = {.group = group, .layout = {.counts = {2}}, .first = first, .scale = scale, .paired = facings == 2};
                    for (int i = 0; i < 2 * facings; ++i) frames.insert(first + i);
                }
                for (int index : {left, right})
                    if (index >= 0)
                    {
                        fighter.fallen[index == right] = group->group_[index]->atGameScale();
                        frames.insert(index);
                    }
            }
            return frames;
        });

    queue.addTextureGroup("奇遇與還招", BattleCommonVfxGroup, LoadPolicy::Required, {}, std::nullopt,
        [](TextureGroup*) {
            std::set<int> frames;
            for (const auto cue : {BattleCommonVfx::CuePositive, BattleCommonVfx::StatusMana,
                    BattleCommonVfx::CueHeal, BattleCommonVfx::DefaultWave,
                    BattleCommonVfx::StatusApplied, BattleCommonVfx::StatusTick, BattleCommonVfx::StatusGuard,
                    BattleCommonVfx::StatusBreak, BattleCommonVfx::StatusRemoved, BattleCommonVfx::CueSword, BattleCommonVfx::CueCleanse})
                selectFrames(frames, battleCommonVfxClip(cue));
            return frames;
        });
    const auto technique = [&](int effect, Technique& look, bool wave = false) {
        queue.addTextureGroup("武學招式", battleVfxGroupPath(effect), LoadPolicy::Required, {}, std::nullopt,
            [&look, &queue, effect, wave](TextureGroup* group) {
                look.profile = battleWugongVfxProfile(effect);
                std::set<int> ids;
                if (wave && (!look.profile || !look.profile->wave))
                {
                    queue.fail(battleVfxGroupPath(effect) + "/wave");
                    return ids;
                }
                if (!look.profile) return ids;
                look.group = group;
                if (look.profile->wave) selectFrames(ids, *look.profile->wave);
                if (!wave)
                {
                    selectFrames(ids, look.profile->flight);
                    for (const auto form : {Battle::BattleAttackForm::Ranged, Battle::BattleAttackForm::Melee,
                             Battle::BattleAttackForm::Chain})
                        selectFrames(ids, battleImpactClip(*look.profile, form));
                    if (look.profile->link) selectFrames(ids, *look.profile->link);
                    if (look.profile->spark) selectFrames(ids, *look.profile->spark);
                }
                return ids;
            });
    };
    constexpr Table<Stage, int> incoming{309, 461, 249, 309, 309, 461, 249, 309};
    technique(incoming[id(stage_)], hostile_);
    std::set<int> sounds{1, 12};
    std::set<int> hitSounds{12, 72};
    const auto magicLook = [&](const ChessMagicDefinition& magic, Technique& look, bool wave) {
        look.style = magic.MagicType;
        look.sound = magic.AttackSoundID;
        look.hitSound = magic.HitSoundID >= 0 ? magic.HitSoundID : 12;
        sounds.insert(look.sound);
        hitSounds.insert(look.hitSound);
        technique(magic.BattleVisualEffectID, look, wave);
    };
    for (int i = 0; i < id(Art::Count); ++i) magicLook(content.move(Art(i)), techniques_[i], false);
    for (int i = 0; i < id(Counter::Count); ++i) magicLook(content.counter(Counter(i)), counters_[i], true);
    for (int sound : sounds) queue.addBattleAudio("出招音效", BattleAudio::Attack, sound);
    for (int sound : hitSounds) queue.addBattleAudio(sound == 72 ? "升級音效" : "命中音效", BattleAudio::Effect, sound);
    for (int bank : {hero, boss})
        queue.addTextureGroup("群俠身法", std::format("fight/fight{:03}", bank), LoadPolicy::Required, {}, std::nullopt,
            [this, bank](TextureGroup* group) { return selectFighter(fighters_[bank], group); });
    queue.add("整備群俠", [this, &content, required = std::move(required)](LoadQueue& loads) -> UiTask<void> {
        for (const auto& actor : content.cast)
            if (!fighters_[actor.fighter].group) loads.fail(std::format("fight/swarm#{}", actor.fighter));
        for (const auto& [pack, sprites] : required)
            packs_[pack] = TextureManager::getInstance()->getTextureGroup(biomeKitTextureGroup(pack));
        const auto& palette = theme();
        for (int i = 0; i < int(tiles_.size()); ++i)
            tiles_[i] = sprite(remapPeriodicBiomeKitGround(palette.ground, i % 8, i / 8));
        for (int i = 0; i < int(pathTiles_.size()); ++i)
            pathTiles_[i] = sprite({palette.path.pack, palette.path.spriteId + i});
        loads.flushAtlas();
        co_return;
    });
}
} // namespace KysChess::Swarm
