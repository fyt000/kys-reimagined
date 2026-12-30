#include "SwarmProgress.h"

#include <algorithm>
#include <bit>
#include <cassert>
#include <fstream>
#include <glaze/json.hpp>

namespace KysChess::Swarm
{
namespace
{
struct ProfileReadOptions : glz::opts
{
    bool validate_trailing_whitespace = true;
};
constexpr ProfileReadOptions ReadOptions{glz::opts{.error_on_missing_keys = true}};
}

// Versions 1 and 2 had six stages. Versions 3 through 6 differ only in feat count.
// Do not accept a truncated current file as an earlier one.
struct OldStage
{
    int bestKills{}, bestSeconds{}, victories{}, bestTier{};
    bool page{};
};
struct OldProfile
{
    int version{}, insight{}, runs{}, victories{}, equipped{};
    std::array<OldStage, 6> stages;
    Table<Perk, int> perks;
    std::array<int, LegacyFeatCount> feats;
    std::optional<glz::raw_json_view> legacy = glz::raw_json_view{};
};
template<int FeatCount>
struct OldProfileWithCourts
{
    int version{}, insight{}, runs{}, victories{}, equipped{};
    Table<Stage, StageRecord> stages{};
    Table<Perk, int> perks{};
    std::array<int, FeatCount> feats{};
    Legacy legacy;
    int pressureLimit{};
    int pressure{};
};

bool Profile::unlocked(Hero hero) const
{
    const auto required = Heroes[id(hero)].requirement;
    return required == Feat::Count || achieved(required);
}

bool Profile::unlocked(Stage stage) const
{
    if (stage == Stage::Bamboo) return true;
    const auto& here = stages[id(stage)];
    const auto& previous = stages[id(stage)-1];
    return here.bestSeconds || here.bestKills || here.victories || here.page || here.courts
        || previous.victories || previous.courts == 7;
}

Studies Profile::studies() const
{
    Studies result;
    for (int i = 0; i < id(Hero::Count); ++i) result.heroes[i] = unlocked(Hero(i));
    for (int i = 0; i < id(Stage::Count); ++i) result.stages[i] = unlocked(Stage(i));
    return result;
}

bool Profile::changePressure(int rank)
{
    if (rank < 0 || rank > PressureMax || rank > pressureLimit + 1) return false;
    if (rank > pressureLimit)
    {
        if (!runs || insight < price(pressureLimit)) return false;
        insight -= price(pressureLimit++);
    }
    pressure = rank;
    return true;
}

int Profile::pageCount() const
{
    return int(std::ranges::count(stages, true, &StageRecord::page));
}

int Profile::achievedCount() const
{
    int total{};
    for (int i = 0; i < id(Feat::Count); ++i) total += achieved(Feat(i));
    return total;
}

int Profile::achievedCount(FeatGroup group) const
{
    int total{};
    for (int i = 0; i < id(Feat::Count); ++i)
        if (Feats[i].group == group) total += achieved(Feat(i));
    return total;
}

bool Profile::train(Perk perk)
{
    auto& rank = perks[id(perk)];
    if (rank == PerkMax || price(rank) > insight) return false;
    insight -= price(rank++);
    return true;
}

Reward Profile::settle(const Expedition& expedition, Outcome outcome, const Record& record)
{
    assert(outcome != Outcome::Playing);
    Reward reward;
    ++runs;
    auto& stage = stages[id(expedition.stage)];
    reward.newPage = record.recovered && !stage.page;
    stage.page |= record.recovered;
    const int cleared = int(record.finds.wonDrum) | (int(record.finds.wonSword) << 1) | (int(record.finds.wonBell) << 2);
    reward.newCourts = cleared & ~stage.courts;
    stage.courts |= cleared;
    stage.bestKills = std::max(stage.bestKills, record.kills);
    stage.bestSeconds = std::max(stage.bestSeconds, record.seconds);
    const bool won = outcome == Outcome::Victory;
    if (won)
    {
        ++stage.victories;
        ++victories;
        stage.bestTier = std::max(stage.bestTier, id(expedition.tier));
    }

    const int earnings = std::min(500, record.kills) / 20 + std::max(0, record.kills - 500) / 110
        + record.seconds / 8 + record.sites * 2 + record.treasure
        + record.trials * 5 + record.champions * 8 + (won ? 40 + id(expedition.stage) * 6 : 0);
    reward.base = percentOf(earnings, expedition.rewardRate());
    if (outcome == Outcome::Retreat) reward.base = percentOf(reward.base, Balance::RetreatReward);

    reward.journey = finishJourney(legacy, expedition, record, outcome);

    const auto advance = [&](Feat feat, int amount) {
        if (achieved(feat)) return;
        auto& progress = feats[id(feat)];
        progress = std::clamp(amount, progress, Feats[id(feat)].goal);
        if (achieved(feat))
        {
            reward.achieved[id(feat)] = true;
            reward.bonus += Feats[id(feat)].rewardInsight();
        }
    };
    const auto hasEvolved = [&](Art art) { return (record.evolvedMask & (1 << id(art))) != 0; };
    const auto hero = expedition.hero;
    const auto stg = expedition.stage;
    const bool veteranPlus = expedition.tier >= Tier::Veteran;
    const int stagesCleared = static_cast<int>(std::ranges::count_if(stages,
        [](const StageRecord& entry) { return entry.victories > 0; }));
    const int questsDone = static_cast<int>(std::ranges::count_if(legacy.stories, &Chapter::complete));

    // Trial (0..19)
    advance(Feat::First, feats[id(Feat::First)] + record.kills);
    advance(Feat::Hunter, record.kills);
    advance(Feat::Pilgrim, feats[id(Feat::Pilgrim)] + record.sites);
    advance(Feat::Collector, record.relics);
    advance(Feat::Mastery, record.evolved);
    advance(Feat::Survivor, record.seconds);
    advance(Feat::Vanquisher, won);
    advance(Feat::Nightmare, won && expedition.tier == Tier::Abyss);
    advance(Feat::Scholar, record.level);
    advance(Feat::Flawless, record.untouched);
    advance(Feat::Explorer, record.trials);
    advance(Feat::Conqueror, stagesCleared);
    advance(Feat::Slayer, record.kills);
    advance(Feat::GrandSlayer, feats[id(Feat::GrandSlayer)] + record.kills);
    advance(Feat::CounterChain, record.counters);
    advance(Feat::MirrorAce, record.reflected);
    advance(Feat::PressureMax, won && expedition.pressure >= PressureMax);
    advance(Feat::AbyssPressure, won && expedition.tier == Tier::Abyss && expedition.pressure >= 3);
    advance(Feat::UntouchedBoss, won && !record.bossWounded);
    advance(Feat::AllPages, pageCount());

    // Heroes (20..51)
    if (hero == Hero::Wanderer)
    {
        advance(Feat::HeroWandererWin, won);
        advance(Feat::HeroWandererFist, record.fistDamage);
    }
    if (hero == Hero::Swordsman)
    {
        advance(Feat::HeroSwordsmanWin, won);
        advance(Feat::HeroSwordsmanCounter, record.counters);
    }
    if (hero == Hero::Healer)
    {
        advance(Feat::HeroHealerWin, won);
        advance(Feat::HeroHealerVenom, record.venomKills);
    }
    if (hero == Hero::Fox)
    {
        advance(Feat::HeroFoxWin, won);
        if (won) advance(Feat::HeroFoxDash, record.dashes);
    }
    if (hero == Hero::Prince)
    {
        advance(Feat::HeroPrinceWin, won);
        advance(Feat::HeroPrinceBeam, hasEvolved(Art::Meridians) && record.level >= 25);
    }
    if (hero == Hero::Maiden)
    {
        advance(Feat::HeroMaidenWin, won);
        advance(Feat::HeroMaidenUntouched, record.untouched);
    }
    if (hero == Hero::Beggar)
    {
        advance(Feat::HeroBeggarWin, won);
        advance(Feat::HeroBeggarCrowd, record.kills);
    }
    if (hero == Hero::Master)
    {
        advance(Feat::HeroMasterWin, won);
        advance(Feat::HeroMasterTaiji, won && (hasEvolved(Art::Taiji) || hasEvolved(Art::Stars)));
    }
    if (hero == Hero::Trickster)
    {
        advance(Feat::HeroTricksterWin, won);
        advance(Feat::HeroTricksterLoot, record.relics);
    }
    if (hero == Hero::Scholar)
    {
        advance(Feat::HeroScholarWin, won);
        advance(Feat::HeroScholarLinks, record.activeLinks);
    }
    if (hero == Hero::Imp)
    {
        advance(Feat::HeroImpWin, won);
        advance(Feat::HeroImpTwin, record.twinProcs);
    }
    if (hero == Hero::Monk)
    {
        advance(Feat::HeroMonkWin, won);
        advance(Feat::HeroMonkWall, record.wallDeflects);
    }
    if (hero == Hero::Invincible)
    {
        advance(Feat::HeroInvincibleWin, won);
        advance(Feat::HeroInvincibleNeedles, record.needleDashes);
    }
    if (hero == Hero::Simpleton)
    {
        advance(Feat::HeroSimpletonWin, won);
        advance(Feat::HeroSimpletonPure, won && record.rerollsUsed == 0);
    }
    if (hero == Hero::Outcast)
    {
        advance(Feat::HeroOutcastWin, won);
        advance(Feat::HeroOutcastBlood, won && record.halfHpBossKill);
    }
    if (hero == Hero::Swordmaiden)
    {
        advance(Feat::HeroSwordmaidenWin, won);
        advance(Feat::HeroSwordmaidenCrit, record.crits);
    }

    // Stages (52..67)
    advance(Feat::StageBambooMaster, won && stg == Stage::Bamboo && !record.gotPoisoned);
    advance(Feat::StageBambooMatchup, won && stg == Stage::Bamboo && hero == Hero::Healer);
    advance(Feat::StagePeachMaster, won && stg == Stage::Peach && veteranPlus);
    advance(Feat::StagePeachMatchup, won && stg == Stage::Peach && (hero == Hero::Maiden || hero == Hero::Prince));
    advance(Feat::StageSummitMaster, std::popcount(unsigned(stages[id(Stage::Summit)].courts)));
    advance(Feat::StageSummitMatchup, won && stg == Stage::Summit && hero == Hero::Swordsman);
    advance(Feat::StageSnowMaster, won && stg == Stage::Snow && !record.gotBleed);
    advance(Feat::StageSnowMatchup, won && stg == Stage::Snow && (hero == Hero::Fox || hero == Hero::Outcast));
    advance(Feat::StageSanctumMaster, won && stg == Stage::Sanctum && veteranPlus);
    advance(Feat::StageSanctumMatchup, won && stg == Stage::Sanctum && (hero == Hero::Beggar || hero == Hero::Simpleton));
    advance(Feat::StagePalaceMaster, won && stg == Stage::Palace && veteranPlus);
    advance(Feat::StagePalaceMatchup, won && stg == Stage::Palace && hero == Hero::Swordsman);
    advance(Feat::StagePassMaster, won && stg == Stage::Pass && veteranPlus);
    advance(Feat::StagePassMatchup, won && stg == Stage::Pass && hero == Hero::Beggar);
    advance(Feat::StageTempleMaster, won && stg == Stage::Temple && veteranPlus);
    advance(Feat::StageAllCleared, stagesCleared);

    // Builds (68..82)
    advance(Feat::BuildQuadMastery, record.evolved);
    advance(Feat::BuildAllHarmonies, record.activeHarmonies);
    advance(Feat::BuildFullSuit, won && record.hasFullGradeSuit);
    advance(Feat::BuildPairingWin, won && record.hasPairing);
    advance(Feat::BuildArsenalFull, legacy.collected());
    advance(Feat::BuildNoDash, won && record.dashes == 0);
    advance(Feat::BuildNoReroll, won && record.rerollsUsed == 0);
    advance(Feat::BuildSpeedLevel, record.level);
    advance(Feat::BuildThunderDragon, hasEvolved(Art::Thunder) && hasEvolved(Art::Dragon));
    advance(Feat::BuildVenomFrost, hasEvolved(Art::Venom) && hasEvolved(Art::Frost));
    advance(Feat::BuildSwordBlade, hasEvolved(Art::Swords) && hasEvolved(Art::Blade));
    advance(Feat::BuildBoardTaiji, hasEvolved(Art::Board) && hasEvolved(Art::Taiji));
    advance(Feat::BuildAllSecrets, std::popcount(unsigned(legacy.secrets)));
    advance(Feat::BuildAllQuests, questsDone);

    // Secrets
    advance(Feat::SecretFistOnly, won && hero == Hero::Wanderer && record.artsLearned == 1);
    advance(Feat::SecretInnRare, won && record.thornHits >= 10);
    advance(Feat::SecretLowAptitude, won && record.hasTwinsRelic
        && !(record.innerMask & (1 << id(InnerSkill::Insight))) && !record.hasStudentTrait);
    advance(Feat::SecretBlindMap, won && expedition.legacy.owns(Artifact::Map) && !record.usedMap);
    if (record.hasKeyAndBomb) advance(Feat::SecretThunderIsle, record.bombBursts);
    advance(Feat::SecretFullHarmony, record.artsMaxed >= ArtLimit && record.innersMaxed >= InnerLimit
        && record.relics >= RelicLimit);
    advance(Feat::SecretSwimmingFish, record.activeLinks);
    advance(Feat::SecretAzureDragon, won && hasEvolved(Art::Dragon) && record.hasNineYang);
    advance(Feat::SecretIronHeart, won && expedition.pressure >= 3 && record.kills >= 517);
    advance(Feat::SecretGrassroots, won && veteranPlus && record.hasPairing && !record.hasFullSuit3);
    advance(Feat::SecretPoetryBlade, won && record.counters >= 10);
    advance(Feat::SecretParryTrio, std::popcount(unsigned(record.counterMask)));
    advance(Feat::SecretForgeReborn, won && stg == Stage::Sanctum && record.tempers >= 2);
    advance(Feat::SecretPocketCat, won && expedition.page != Stage::Count
        && record.relics >= RelicLimit && record.hasAllGearSlots);
    advance(Feat::SecretZenMaster, won && stg == Stage::Temple && expedition.tier >= Tier::Normal
        && !record.finds.revived && !record.anyRevived);
    advance(Feat::SecretSunflower, won && stg == Stage::Palace && record.reflected >= 10);
    advance(Feat::SecretTaixuan, won && record.hasTaixuanMax && record.rerollsUsed == 0);
    advance(Feat::SecretBloodCity, won && record.hasBloodArt && record.halfHpBossKill);
    advance(Feat::SecretFoshan, record.fengGuardsDefeated);
    int signatures{};
    for (int i = 0; i < id(Stage::Count); ++i)
        if (stages[i].page && *Pages[i].signature) ++signatures;
    advance(Feat::SecretDream, signatures);
    advance(Feat::SecretEscort, veteranPlus && stg == Stage::Summit && record.finds.wonBell
        && record.finds.shipments() >= 2);
    advance(Feat::SecretPrequel, record.brewedMedicine);
    if (record.hiddenVictory != Feat::Count) advance(record.hiddenVictory, 1);

    insight += reward.total();
    return reward;
}

bool Profile::valid() const
{
    const auto counter = [](int n) { return n >= 0 && n <= 1'000'000'000; };
    if (version != Version || !legacy.valid() || !counter(insight) || !counter(runs) || victories < 0 || victories > runs) return false;
    if (pressure < 0 || pressure > pressureLimit || pressureLimit > PressureMax) return false;
    if (equipped != -1 && (equipped < 0 || equipped >= id(Stage::Count) || !stages[equipped].page)) return false;
    for (int rank : perks)
        if (rank < 0 || rank > PerkMax) return false;
    for (int i = 0; i < id(Feat::Count); ++i)
        if (feats[i] < 0 || feats[i] > Feats[i].goal) return false;
    std::int64_t wins{};
    for (const auto& stage : stages)
    {
        if (!counter(stage.bestKills) || !counter(stage.bestSeconds) || !counter(stage.victories)
            || stage.courts < 0 || stage.courts > 7 || stage.bestTier < -1 || stage.bestTier >= id(Tier::Count)
            || (stage.bestTier == -1) != (stage.victories == 0)) return false;
        wins += stage.victories;
    }
    return wins == victories;
}

std::optional<Profile> loadProfile(const std::filesystem::path& path)
{
    std::error_code error;
    if (!std::filesystem::exists(path, error) && !error) return Profile{};
    std::ifstream input(path, std::ios::binary);
    if (!input) return std::nullopt;
    const std::string data(std::istreambuf_iterator<char>(input), {});
    return parseProfile(data);
}

std::optional<Profile> parseProfile(std::string_view data)
{
    Profile profile;
    // A shorter JSON array leaves missing entries untouched. Distinguish them from valid zeroes.
    const auto prepare = [](auto& value) {
        value.perks.fill(-1);
        value.feats.fill(-1);
        for (auto& stage : value.stages) stage.bestKills = -1;
    };
    prepare(profile);
    const auto prepareCollection = [](Legacy& legacy) {
        legacy.ranks.fill(-1);
        legacy.worn.fill(-2);
        legacy.stories.fill({-1, -1});
    };
    prepareCollection(profile.legacy);
    if (glz::read<ReadOptions>(profile, data) || profile.version != Profile::Version)
    {
        const auto migrate = [&](auto old, int version)
        {
            prepare(old);
            prepareCollection(old.legacy);
            if (glz::read<ReadOptions>(old, data) || old.version != version) return false;
            profile = {.insight = old.insight, .runs = old.runs, .victories = old.victories,
                .equipped = old.equipped, .stages = old.stages, .perks = old.perks,
                .legacy = old.legacy, .pressureLimit = old.pressureLimit, .pressure = old.pressure};
            std::ranges::copy(old.feats, profile.feats.begin());
            return true;
        };
        if (!migrate(OldProfileWithCourts<V5FeatCount>{}, 5)
            && !migrate(OldProfileWithCourts<V4FeatCount>{}, 4)
            && !migrate(OldProfileWithCourts<LegacyFeatCount>{}, 3))
        {
            OldProfile original;
            prepare(original);
            if (glz::read<ReadOptions>(original, data) || !original.legacy ||
                (original.version != 1 && original.version != 2))
                return std::nullopt;
            profile = {.insight = original.insight, .runs = original.runs, .victories = original.victories,
                .equipped = original.equipped, .perks = original.perks};
            std::ranges::copy(original.feats, profile.feats.begin());
            if (original.version == 2)
            {
                prepareCollection(profile.legacy);
                if (glz::read<ReadOptions>(profile.legacy, original.legacy->str)
                    || profile.legacy.secrets >= (1 << original.stages.size())) return std::nullopt;
            }
            else if (!original.legacy->str.empty()) return std::nullopt;
            std::ranges::transform(original.stages, profile.stages.begin(), [](OldStage old) {
                return StageRecord{old.bestKills, old.bestSeconds, old.victories, old.bestTier, old.page};
            });
        }
    }
    if (!profile.valid()) return std::nullopt;
    return profile;
}

std::optional<std::string> serializeProfile(const Profile& profile)
{
    assert(profile.valid());
    std::string data;
    if (glz::write<glz::opts{.prettify = true}>(profile, data)) return std::nullopt;
    return data;
}

bool saveProfile(const std::filesystem::path& path, const Profile& profile)
{
    const auto data = serializeProfile(profile);
    if (!data) return false;
    std::error_code error;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), error);
    if (error) return false;
    auto temporary = path;
    temporary += ".tmp";
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    file.write(data->data(), static_cast<std::streamsize>(data->size()));
    file.close();
    if (!file) return false;
    std::filesystem::rename(temporary, path, error);
    return !error;
}
} // namespace KysChess::Swarm
