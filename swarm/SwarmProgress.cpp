#include "SwarmProgress.h"

#include <algorithm>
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

// The first two editions had exactly six stages. Only the second included
// the collection. Do not accept a truncated current file as an earlier one.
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
    Table<Feat, int> feats;
    std::optional<glz::raw_json_view> legacy = glz::raw_json_view{};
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
    reward.base = earnings * expedition.rewardRate() / (outcome == Outcome::Retreat ? 200 : 100);

    const auto advance = [&](Feat feat, int amount) {
        if (achieved(feat)) return;
        auto& progress = feats[id(feat)];
        progress = std::clamp(amount, progress, Feats[id(feat)].goal);
        if (achieved(feat))
        {
            reward.achieved[id(feat)] = true;
            reward.bonus += 25;
        }
    };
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
    advance(Feat::Conqueror, static_cast<int>(std::ranges::count_if(stages,
        [](const StageRecord& entry) { return entry.victories > 0; })));
    reward.journey = finishJourney(legacy, expedition, record, outcome);
    insight += reward.total();
    return reward;
}

bool Profile::valid() const
{
    const auto counter = [](int n) { return n >= 0 && n <= 1'000'000'000; };
    if (version != 3 || !legacy.valid() || !counter(insight) || !counter(runs) || victories < 0 || victories > runs) return false;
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
    if (glz::read<ReadOptions>(profile, data))
    {
        OldProfile original;
        prepare(original);
        if (glz::read<ReadOptions>(original, data) || !original.legacy ||
            (original.version != 1 && original.version != 2))
            return std::nullopt;
        profile = {.insight = original.insight, .runs = original.runs, .victories = original.victories,
            .equipped = original.equipped, .perks = original.perks, .feats = original.feats};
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
    if (!profile.valid()) return std::nullopt;
    return profile;
}

bool saveProfile(const std::filesystem::path& path, const Profile& profile)
{
    assert(profile.valid());
    std::string data;
    if (glz::write<glz::opts{.prettify = true}>(profile, data)) return false;
    std::error_code error;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), error);
    if (error) return false;
    auto temporary = path;
    temporary += ".tmp";
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    file.write(data.data(), static_cast<std::streamsize>(data.size()));
    file.close();
    if (!file) return false;
    std::filesystem::rename(temporary, path, error);
    return !error;
}
} // namespace KysChess::Swarm
