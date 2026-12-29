#include "SwarmJourney.h"
#include "SwarmProgress.h"

#include <bit>
#include <cassert>
#include <utility>

namespace KysChess::Swarm
{
bool Legacy::unlocked(Relic relic) const
{
    const auto it = std::ranges::find(Deeds, relic, &DeedInfo::treasure);
    return it == Deeds.end() || achieved(Deed(it-Deeds.begin()));
}

bool Legacy::knows(Trait trait) const
{
    for (int i = 0; i < id(Quest::Count); ++i)
        if (Quests[i].teaches == trait) return stories[i].complete();
    return true;
}

Piece Legacy::equipped(Slot slot) const
{
    const int index = worn[id(slot)];
    return index < 0 ? Piece{} : Piece{Gear(index), ranks[index]};
}

bool Legacy::equip(Gear gear)
{
    if (!ranks[id(gear)]) return false;
    auto& slot = worn[id(slotOf(gear))];
    slot = slot == id(gear) ? -1 : id(gear);
    return true;
}

bool Legacy::valid() const
{
    if (artifacts < 0 || artifacts >= (1 << id(Artifact::Count)) ||
        secrets < 0 || secrets >= (1 << id(Stage::Count)) ||
        deeds < 0 || deeds >= (1 << id(Deed::Count)) ||
        tracked < -1 || tracked >= id(Quest::Count)) return false;
    for (int rank : ranks)
        if (rank < 0 || rank > GearMax) return false;
    for (int i = 0; i < id(Slot::Count); ++i)
    {
        const int piece = worn[i];
        if (piece == -1) continue;
        if (piece < 0 || piece >= id(Gear::Count) || !ranks[piece] || slotOf(Gear(piece)) != Slot(i)) return false;
    }
    for (int i = 0; i < id(Quest::Count); ++i)
    {
        const auto& chapter = stories[i];
        if (chapter.step < 0 || chapter.step > Chapters || chapter.progress < 0) return false;
        if (chapter.complete() ? chapter.progress != 0 : chapter.progress >= Quests[i].tasks[chapter.step].target)
            return false;
    }
    return tracked == -1 || !stories[tracked].complete();
}

namespace
{
int currentProgress(const Legacy& legacy, const Expedition& run, const Record& record, Quest quest, Outcome outcome)
{
    const auto& chapter = legacy.stories[id(quest)];
    assert(!chapter.complete());
    const auto& task = Quests[id(quest)].tasks[chapter.step];
    const auto& finds = record.finds;
    const auto amount = [&]() -> int {
        switch (task.goal)
        {
        case Goal::Map: return ((finds.artifacts | legacy.artifacts) & (1 << id(Artifact::Map))) != 0;
        case Goal::Sites: return record.sites;
        case Goal::Scrolls: return record.recovered;
        case Goal::Find: return finds.acquired;
        case Goal::Send: return finds.shipments();
        case Goal::Suit: return finds.largestSet;
        case Goal::Champions: return record.champions;
        case Goal::Sword: return finds.wonSword;
        case Goal::Veteran: return outcome == Outcome::Victory && run.tier >= Tier::Veteran;
        case Goal::Unhurt: return record.untouched;
        case Goal::Drum: return finds.wonDrum;
        case Goal::Victory: return outcome == Outcome::Victory && !finds.revived;
        case Goal::Forms: return finds.forms;
        case Goal::Evolved: return record.evolved;
        case Goal::Level: return record.level;
        case Goal::Bell: return finds.wonBell;
        case Goal::Shrine: return finds.shrine;
        case Goal::Secrets: return std::popcount(unsigned(legacy.secrets | (int(finds.shrine) << id(run.stage))));
        }
        std::unreachable();
    }();
    const auto total = task.cumulative ? amount + chapter.progress : amount;
    return std::min(total, task.target);
}
}

int objectiveProgress(const Expedition& run, const Record& record, Quest quest, Outcome outcome)
{
    return currentProgress(run.legacy, run, record, quest, outcome);
}

JourneyReward finishJourney(Legacy& legacy, const Expedition& run, const Record& record, Outcome outcome)
{
    const auto& finds = record.finds;
    JourneyReward reward;
    reward.artifacts = finds.artifacts & ~legacy.artifacts;
    reward.secret = finds.shrine && !legacy.knows(run.stage);
    if (reward.secret) reward.insight += 50;
    const auto grant = [&](Deed deed, bool earned) {
        if (!earned || legacy.achieved(deed)) return;
        reward.deeds |= 1 << id(deed);
        reward.insight += DeedReward;
    };
    grant(Deed::SwiftPage, finds.earlyPage);
    grant(Deed::Trials, finds.wonSword && finds.wonBell && finds.wonDrum);
    grant(Deed::Courier, outcome == Outcome::Victory && finds.shipments() >= 2);
    grant(Deed::Elements, finds.elements);
    grant(Deed::TwinForms, finds.hiddenForms >= 2);
    grant(Deed::Rebirth, outcome == Outcome::Victory && finds.revived);
    legacy.deeds |= reward.deeds;
    // A chapter is accepted at departure. All contracts run in parallel, but
    // work on the next chapter starts only after the current one is turned in.
    for (int i = 0; i < id(Quest::Count); ++i)
    {
        auto& chapter = legacy.stories[i];
        if (chapter.complete()) continue;
        // A single-run objective displays the current attempt on the field.
        // The journal keeps the best attempt, never the sum of failed runs.
        chapter.progress = std::max(chapter.progress, currentProgress(legacy, run, record, Quest(i), outcome));
        if (chapter.progress < Quests[i].tasks[chapter.step].target) continue;
        reward.advanced[i] = true;
        reward.insight += ChapterRewards[chapter.step];
        ++chapter.step;
        chapter.progress = 0;
    }
    if (legacy.tracked >= 0 && legacy.stories[legacy.tracked].complete())
    {
        legacy.tracked = -1;
        for (int i = 0; i < id(Quest::Count); ++i)
            if (!legacy.stories[i].complete()) { legacy.tracked = i; break; }
    }
    legacy.artifacts |= finds.artifacts;
    if (reward.secret) legacy.secrets |= 1 << id(run.stage);
    for (int i = 0; i < id(Gear::Count); ++i)
    {
        int rank = finds.shipped[i];
        if (outcome == Outcome::Victory && finds.trophy.gear == Gear(i))
            rank = std::max(rank, finds.trophy.rank);
        if (rank > legacy.ranks[i]) reward.returned[i] = legacy.ranks[i] = rank;
    }
    return reward;
}
} // namespace KysChess::Swarm
