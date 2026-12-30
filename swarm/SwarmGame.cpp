#include "SwarmGame.h"
#include "battle/BattleRuntimeEffects.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <numbers>
#include <utility>

namespace KysChess::Swarm
{
namespace
{
constexpr float Tau = 2 * std::numbers::pi_v<float>;
constexpr int FengChargeInterval = 38;

struct Archetype
{
    float size;
    float health;
    float speed;
    int power;
};

constexpr std::array Types{
    Archetype{12, 1.f, 1.f, 9}, Archetype{10, .72f, 1.38f, 7}, Archetype{16, 2.4f, .76f, 16},
    Archetype{12, 1.f, .92f, 10}, Archetype{14, 1.35f, 1.04f, 14},
    Archetype{21, 10.f, .96f, 18}, Archetype{33, 1.f, 1.02f, 24}, Archetype{11, .46f, 1.18f, 5},
    Archetype{23, 21.f, 1.20f, 17}, Archetype{27, 1.f, 1.26f, 19}, Archetype{19, 7.2f, 1.18f, 14},
    Archetype{20, 24.f, 1.24f, 24}, Archetype{30, 1.f, 1.34f, 76}, Archetype{14, 2.f, 1.16f, 20},
};
static_assert(Types.size() == id(Kind::Star) + 1);

float moveSpeed(const Combat& fight, const Battle::BattleRuntimeUnitRecord& unit, float base)
{
    // Keep the scene's fractional pace while using the engine's speed modifiers.
    if (unit.status.statuses.empty()) return base;
    return base * (.01f * Battle::effectAndAreaAdjustedSpeed(fight.battle.runtime(), unit.id, 100));
}

// Read one captain's orders for the following ranks in the same movement pass.
// The march only supplies a steering goal. Doors, terrain, status and knockback
// remain authoritative and no fighter is snapped back to a station.
struct March
{
    int captain{};
    Pointf center;
    Pointf forward;
    float spread{};

    Pointf goal(Enemy& e, Pointf player, Pointf aim, float distance2, int frame, float& speed)
    {
        if (e.captain())
        {
            if (distance2 < 135*135 || e.charging || (e.kind == Kind::Archer && e.winding))
            {
                e.post = {};
                return player;
            }
            captain = e.serial;
            center = e.position;
            forward = aim;
            spread = std::min(1.f, (std::sqrt(distance2) - 95) / 210);
            if (e.faction().formation == Formation::Serpent)
                return player + perpendicular(aim) * (std::sin(frame * .042f + e.serial) * 155 * spread);
            return player;
        }
        if (captain != e.post.captain || distance2 < 84*84)
        {
            e.post = {};
            return player;
        }
        const auto station = center + formationOffset(forward, e.post.offset) * spread;
        const float error = lengthSquared(station - e.position);
        if (error > 262 * 262)
        {
            e.post = {};
            return player;
        }
        speed = std::min(speed * 1.12f, 9.f * std::sqrt(error));
        return station;
    }
};
}

Game::Game(Expedition expedition, const Table<Perk, int>& perks, const Catalog& catalog, Techniques links) :
    Game(expedition, perks, catalog, std::move(links), World(expedition)) {}

Game::Game(Expedition expedition, const Table<Perk, int>& perks, const Catalog& catalog, Techniques links, World layout) :
    fight_(expedition, perks, catalog, std::move(links), std::move(layout)), roster_(catalog)
{
    // The advance party leaves the east and west halls accessible. A second
    // detachment closes from farther out as the first one breaks.
    const auto sect = Territories[id(expedition.stage)].home;
    const float bearing = 1.22f + (expedition.seed % 71) * .01f;
    fight_.world.routeTo(fight_.player.position);
    squad(sect, polar(bearing) * -302, 5, {Kind::Foot, Kind::Foot, Kind::Foot});
    squad(sect, polar(Tau*.5f - bearing) * 483, 7, {Kind::Guard, Kind::Foot, Kind::Foot});
}

int Game::experienceNeeded() const
{
    const int level = fight_.player.level;
    return 12 + level * 5 + (level * level * (level + 12)) / 24;
}

const Enemy* Game::duel() const
{
    // The optional fight takes the bar from champions, but never from the dream lord.
    const Enemy* champion{};
    const Enemy* keeper{};
    const Enemy* elite{};
    for (const auto& e : fight_.crowd.enemies)
    {
        if (e.kind == Kind::Boss || (hiddenOpponent(e.kind) && !bossArrived())) return &e;
        if (e.kind == Kind::Champion && !champion) champion = &e;
        if (e.kind == Kind::Keeper) keeper = &e;
        if (e.kind == Kind::Elite && !elite && e.pattern && lengthSquared(e.position - fight_.player.position) < 510*510)
            elite = &e;
    }
    return champion ? champion : keeper ? keeper : elite;
}

Opponent Game::opponent(const Enemy* current) const
{
    if (current && hiddenOpponent(current->kind))
    {
        const auto& fight = HiddenFights[id(fight_.expedition.stage)];
        if (fight_.fengShielded())
            return {fight.foe.name, current->unit->headId, "護體或輕功接下衝鋒，再用回鋒擊中家丁，破除四人護體。"};
        return {fight.foe.name, current->unit->headId, fight_.fengPatched ?
            "削弱補丁已生效。擊敗四名家丁可得裝備。" : fight.hint};
    }
    if (current && current->kind == Kind::Keeper) return {"守卷人", current->unit->headId, "擊敗守卷人，奪回殘卷。"};
    if (current && current->kind == Kind::Elite)
        return {current->faction().elite.name, current->unit->headId, current->faction().drill().eliteMove};
    if (current ? current->kind == Kind::Boss : nextEncounter() == bossTime())
    {
        const auto& stage = Stages[id(fight_.expedition.stage)];
        return {stage.boss, fight_.catalog.bosses[id(fight_.expedition.stage)].head, stage.danger};
    }
    const int index = id(current ? current->sect : championSect(fight_.expedition, nextEncounter()));
    const auto& sect = Sects[index];
    return {sect.champion.name, fight_.catalog.garrisons[index].champion.head, ChampionHints[id(sect.style)]};
}

void Game::notify(Notice notice, Sect sect)
{
    assert((notice >= Notice::Ambush) == (sect != Sect::Count));
    // A chest or trial can open a choice on the very same frame as a discovery.
    const auto current = this->notice();
    const bool discovery = current == Notice::Page || current == Notice::ArtifactClue ||
        current == Notice::Map || current == Notice::Courier || current == Notice::Compass;
    if (discovery && (notice == Notice::Treasure || notice == Notice::Bank
        || notice == Notice::Power || notice == Notice::Rest || notice == Notice::Mastery)) return;
    notice_ = notice;
    announced_ = sect;
    customNotice_.clear();
    noticeTime_ = ticks(2.4f);
}

bool Game::owns(Artifact item) const
{
    return fight_.expedition.legacy.owns(item) || (fight_.record.finds.artifacts & (1 << id(item)));
}

void Game::discover(Artifact item)
{
    assert(fight_.expedition.legacy.nextArtifact() == item && !owns(item));
    fight_.record.finds.artifacts |= 1 << id(item);
    fight_.playerCue(BattleCommonVfx::CuePositive);
    notify(item == Artifact::Map ? Notice::Map : item == Artifact::Seal ? Notice::Courier : Notice::Compass);
}

bool Game::canVisitPost() const
{
    const auto& legacy = fight_.expedition.legacy;
    if (legacy.owns(Artifact::Seal)) return true;
    if (legacy.nextArtifact() != Artifact::Seal) return false;
    for (int i = 0; i < id(Slot::Count); ++i)
        if (fight_.build.worn(Slot(i)).rank >= 2) return true;
    return false;
}

int Game::progress(Quest quest) const
{
    return objectiveProgress(fight_.expedition, fight_.record, quest, outcome_);
}

int Game::deliveries() const
{
    const auto& finds = fight_.record.finds;
    return int(owns(Artifact::Seal)) + int(finds.extraDelivery) - finds.shipments();
}

bool Game::canShip(Slot slot) const
{
    const auto piece = fight_.build.worn(slot);
    if (outcome_ != Outcome::Playing || offer_ || !piece || !deliveries()) return false;
    const int i = id(piece.gear);
    return !fight_.record.finds.shipped[i] && piece.rank > fight_.expedition.legacy.ranks[i];
}

void Game::outfitChanged(int previousLife)
{
    const int life = fight_.build.stats().life;
    // Taking off a coat lowers the cap but can never kill an injured hero.
    fight_.restore(std::max(0, life-previousLife));
    fight_.refreshBuild();
    auto& best = fight_.record.finds.largestSet;
    best = std::max(best, fight_.build.largestSet());
}

bool Game::ship(Slot slot)
{
    if (!canShip(slot)) return false;
    auto& build = fight_.build;
    const auto piece = build.worn(slot);
    const auto life = build.stats().life;
    fight_.record.finds.shipped[id(piece.gear)] = piece.rank;
    build.remove(slot);
    outfitChanged(life);
    notify(Notice::Sent);
    return true;
}

void Game::awardTrophy()
{
    auto& finds = fight_.record.finds;
    for (int i = 0; i < id(Slot::Count); ++i)
    {
        const auto piece = fight_.build.worn(Slot(i));
        if (!piece || piece.rank <= finds.trophy.rank) continue;
        const int index = id(piece.gear);
        if (piece.rank > std::max(finds.shipped[index], fight_.expedition.legacy.ranks[index]))
            finds.trophy = piece;
    }
}

int Game::grade() const
{
    return 1 + int(fight_.expedition.tier >= Tier::Veteran) + int(fight_.record.seconds >= 90);
}

void Game::visit(const Landmark& site)
{
    auto& f = fight_;
    const auto source = site.source;
    ++f.record.sites;
    if (f.build.has(Relic::Key)) f.build.gainReroll();
    if (f.build.has(Trait::Pilgrim))
    {
        absorb();
        f.restore(8);
    }
    switch (source)
    {
    case Source::Map: discover(Artifact::Map); return;
    case Source::Courier:
        if (!owns(Artifact::Seal)) discover(Artifact::Seal);
        else
        {
            f.record.finds.extraDelivery = true;
            notify(Notice::Stamp);
        }
        return;
    case Source::Shrine:
        f.record.finds.shrine = true;
        notify(Notice::ShrineFound);
        f.playerCue(BattleCommonVfx::CuePositive);
        offer_ = f.build.equipment(f.random, source, GearMax);
        return;
    case Source::Arsenal:
        offer_ = f.build.equipment(f.random, source, grade(), site.specialty);
        return;
    case Source::Scroll:
        spawn(Kind::Keeper, f.world.muster(f.world.scroll(), f.player.position), f.world.scroll().sect);
        notify(Notice::Keeper);
        return;
    case Source::Spring:
        if (f.world.springsVisited() > 1)
        {
            const bool brew = f.record.tempers && !f.record.brewedMedicine;
            f.record.brewedMedicine |= brew;
            f.medicine(brew ? f.build.stats().life : f.build.stats().life / 4);
            absorb();
            notify(brew ? Notice::Medicine : Notice::Rest);
            return;
        }
        if (!owns(Artifact::Map)) notify(Notice::ArtifactClue);
        break;
    case Source::Stele:
        if (!owns(Artifact::Map)) notify(Notice::ArtifactClue);
        else if (!f.world.scroll().visited) notify(Notice::Clue);
        break;
    default: break;
    }
    offer_ = f.build.draw(f.random, source, site.treasure);
}

void Game::decide()
{
    auto& f = fight_;
    auto& player = f.player;
    // Keep excess jade in the bar. Picking up a whole field should still
    // leave time to try each technique before the next automatic choice.
    const bool ready = f.frame >= nextReward_;
    if (!levelWait() && player.xp >= experienceNeeded())
    {
        player.xp -= experienceNeeded();
        ++player.level;
        nextLevel_ = f.frame + ticks(player.level < 5 ? 12.f : player.level < 12 ? 8.f : 6.f);
        f.restore(1);
        const auto row = std::ranges::find(TraitLevels, player.level);
        offer_ = row == TraitLevels.end() ? f.build.draw(f.random, Source::Level) :
            f.build.traitChoice(f.random, int(row - TraitLevels.begin()));
    }
    else if (ready && pendingEquipment_)
    {
        --pendingEquipment_;
        offer_ = f.build.equipment(f.random, Source::Arsenal, grade());
    }
    else if (ready && pendingChests_)
    {
        --pendingChests_;
        offer_ = f.build.draw(f.random, Source::Chest);
    }
    else if (const auto found = f.world.visit(player.position, trial_.remaining > 0, !canVisitPost()))
        visit(*found);
    // A full category would only yield the same three generic fallback cards every time.
    if (offer_ && offer_->cards.front().gift == Gift::Power)
    {
        if (offer_->source == Source::Level)
        {
            f.build.take({Gift::Power});
            notify(Notice::Power);
        }
        else
        {
            f.record.treasure += 8;
            notify(Notice::Bank);
        }
        offer_.reset();
    }
    f.record.level = player.level;
}

bool Game::reroll()
{
    if (!offer_ || !fight_.build.canReroll(*offer_)) return false;
    fight_.build.reroll(fight_.random, *offer_);
    ++fight_.record.rerollsUsed;
    return true;
}

bool Game::banish(int card)
{
    if (!offer_ || !fight_.build.canBanish(*offer_, card)) return false;
    return fight_.build.banish(fight_.random, *offer_, card);
}

bool Game::skipOffer()
{
    if (!offer_ || !fight_.build.canSkip(*offer_)) return false;
    auto& f = fight_;
    f.build.spendSkip();
    offer_.reset();
    const int bonusXp = std::max(5, experienceNeeded() * 3 / 10);
    f.player.xp += float(bonusXp);
    f.restore(10);
    notice_ = Notice::None;
    announced_ = Sect::Count;
    customNotice_ = std::format("略過選擇   ·   閱歷 +{}、生命 +10", bonusXp);
    noticeTime_ = ticks(2.4f);
    f.player.unit->invincible = std::max(f.player.unit->invincible, ticks(.42f));
    nextReward_ = f.frame + RewardInterval;
    decide();
    return true;
}

void Game::seekHiddenFight()
{
    auto& f = fight_;
    const auto mark = f.hiddenMark();
    if (!mark) return;
    const auto& p = f.player;
    const auto offset = p.position - *mark;
    const float d2 = lengthSquared(offset);
    if (d2 > 92*92)
    {
        ritualStep_ = 0;
        return;
    }
    switch (f.expedition.stage)
    {
    case Stage::Bamboo:
        if (d2 > 36*36 || lengthSquared(p.position-p.previous) > 0) ritualStep_ = 0;
        else ++ritualStep_;
        if (ritualStep_ < ticks(3)) return;
        break;
    case Stage::Peach:
        if (d2 > 36*36 || p.guard != Player::GuardDuration) return;
        break;
    case Stage::Summit:
        // Cross both edges of the slab. Holding one direction cannot repeat a step.
        if (std::abs(offset.y) > 32) ritualStep_ = 0;
        else if ((ritualStep_ == 1 ? offset.x : -offset.x) >= 24) ++ritualStep_;
        if (ritualStep_ < 3) return;
        break;
    case Stage::Sanctum:
    {
        // Clockwise from north. Cutting through the center or reversing breaks the circle.
        if (d2 < 22*22) ritualStep_ = 0;
        const auto axis = polar((ritualStep_-1)*Tau/4);
        if (dot(offset, axis) >= 24 && std::abs(dot(offset, perpendicular(axis))) <= 22) ++ritualStep_;
        else if (ritualStep_ && dot(offset, axis) < -24) ritualStep_ = 0;
        if (ritualStep_ < 5) return;
        break;
    }
    case Stage::Pass:
        if (d2 > 36*36 || !p.landed) return;
        break;
    default: std::unreachable();
    }
    f.secretFound = true;
    if (f.expedition.stage == Stage::Peach)
    {
        for (int i = 0; i < FengGuardCount; ++i)
        {
            spawn(Kind::FengGuard, spawnPoint(i*Tau/4, 278), FengUniform);
            f.crowd.enemies.back().cooldown = 30 + FengChargeInterval * i;
        }
        notify(Notice::FengGuards);
    }
    else
    {
        spawn(Kind::HiddenBoss, spawnPoint(float((-*mark).getAngle()), 332), Sect::Count);
        f.crowd.enemies.back().cooldown = 30;
        notify(Notice::HiddenFight);
    }
}

bool Game::passEquipment()
{
    if (!offer_ || offer_->cards[0].gift != Gift::Gear) return false;
    fight_.record.treasure += 8;
    if (offer_->source == Source::Shrine && canMeetFengGuards(fight_.expedition)) fight_.fengInvited = true;
    if (notice() != Notice::ShrineFound) notify(Notice::Bank);
    offer_.reset();
    nextReward_ = fight_.frame + RewardInterval;
    decide();
    return true;
}

void Game::choose(int card)
{
    assert(offer_ && card >= 0 && card < offer_->count);
    auto& f = fight_;
    const auto choice = offer_->cards[card];
    const auto source = offer_->source;
    const auto previous = f.build.stats();
    Table<Combo, bool> combosBefore{};
    for (int i = 0; i < id(Combo::Count); ++i) combosBefore[i] = f.build.comboActive(Combo(i));
    offer_.reset();
    f.build.take(choice);
    outfitChanged(previous.life);
    if (choice.gift == Gift::Heal || (choice.gift == Gift::Treasure && Relic(choice.key) == Relic::Jade))
        f.medicine(f.build.stats().life);
    if (choice.gift == Gift::Insight) f.record.treasure += 12;
    if (choice.gift == Gift::Magnet) absorb();
    if (choice.gift == Gift::Challenge) startTrial(source);
    if (choice.gift == Gift::Treasure) notify(Notice::Treasure);
    auto& finds = f.record.finds;
    if (choice.gift == Gift::Gear)
    {
        ++finds.acquired;
        if (source != Source::Shrine) notify(Notice::Equipped);
    }
    if (choice.gift == Gift::Temper)
    {
        ++f.record.tempers;
        notify(Notice::Tempered);
    }
    if (choice.gift == Gift::Form)
    {
        ++finds.forms;
        if (Form(choice.ranks) == Form::Hidden) ++finds.hiddenForms;
        notify(Notice::Path);
    }
    if (choice.gift == Gift::Trait) notify(Notice::Trait);
    const bool newMastery = f.build.evolvedCount() > f.record.evolved;
    if (newMastery) notify(Notice::Mastery);
    // Record a clear confirmation toast so players always see what was picked.
    std::vector<Combo> awakenedCombos;
    for (int i = 0; i < id(Combo::Count); ++i)
        if (!combosBefore[i] && f.build.comboActive(Combo(i))) awakenedCombos.push_back(Combo(i));
    std::string comboNotice;
    if (awakenedCombos.size() == 1)
    {
        const auto& c = Combos[id(awakenedCombos.front())];
        comboNotice = std::format("武功組合啟用「{}」   ·   {}", c.name, c.summary);
    }
    else if (awakenedCombos.size() > 1)
    {
        std::string names;
        for (const auto c : awakenedCombos)
        {
            if (!names.empty()) names += "、";
            names += Combos[id(c)].name;
        }
        comboNotice = std::format("武功組合啟用「{}」", names);
    }
    if (!comboNotice.empty())
    {
        customNotice_ = comboNotice;
        noticeTime_ = ticks(3.4f);
    }
    else if (choice.gift == Gift::Form && !pendingComboNotice_.empty())
    {
        customNotice_ = std::move(pendingComboNotice_);
        pendingComboNotice_.clear();
        noticeTime_ = ticks(3.4f);
    }
    else if (!newMastery && (choice.gift == Gift::Technique || choice.gift == Gift::Inner || choice.gift == Gift::Treasure || choice.gift == Gift::Form || choice.gift == Gift::Trait))
    {
        if (choice.gift == Gift::Technique)
            customNotice_ = std::format("已選武學「{}」{} 重", f.catalog.move(Art(choice.key)).Name, f.build.rank(Art(choice.key)));
        else if (choice.gift == Gift::Inner)
            customNotice_ = std::format("已選內功「{}」{} 重", f.catalog.inner(InnerSkill(choice.key)).Name, f.build.rank(InnerSkill(choice.key)));
        else if (choice.gift == Gift::Treasure)
            customNotice_ = std::format("獲得珍寶「{}」", f.catalog.item(Relics[choice.key].item).name);
        else if (choice.gift == Gift::Form)
            customNotice_ = std::format("選定分支「{} · {}」", f.catalog.move(Art(choice.key)).Name, formInfo(Art(choice.key), Form(choice.ranks)).name);
        else if (choice.gift == Gift::Trait)
            customNotice_ = std::format("領悟特質「{}」", Traits[choice.key].name);
        noticeTime_ = ticks(2.6f);
    }
    f.record.evolved = f.build.evolvedCount();
    finds.elements = f.build.evolved(Art::Frost) && f.build.evolved(Art::Flames);
    f.record.relics = f.build.relicCount();
    f.player.unit->invincible = std::max(f.player.unit->invincible, ticks(.42f));
    nextReward_ = f.frame + RewardInterval;
    if (choice.gift == Gift::Technique)
    {
        const Art art = Art(choice.key);
        if (f.build.rank(art) >= FormRank && f.build.form(art) == Form::None)
        {
            if (!comboNotice.empty()) pendingComboNotice_ = std::move(comboNotice);
            offer_ = f.build.formChoice(art, f.knowsHiddenForm(art));
            return;
        }
    }
    decide();
}

void Game::retreat()
{
    fight_.syncRecord();
    outcome_ = Outcome::Retreat;
}

void Game::move(Input input)
{
    auto& f = fight_;
    auto& p = f.player;
    p.previous = p.position;
    p.previousStride = p.stride;
    p.landed = false;
    if (p.guard) --p.guard;
    if (p.guardDelay) --p.guardDelay;
    if (p.unit->controlled()) return;
    if (p.dashDelay) --p.dashDelay;
    const bool moving = lengthSquared(input.move) > .001f;
    if (moving && !p.dash)
    {
        p.heading = direction(input.move);
        if (f.frame - p.lastCast > 18) p.facing = p.heading;
    }
    if (input.guard && !p.guardDelay && !p.guard) f.guard();
    if (input.dash && !p.dashDelay) f.dash();
    if (!moving && !p.dash)
    {
        p.previousStride = p.stride = 0;
        return;
    }
    const Pointf velocity = p.heading * ((p.dash ? 640.f : moveSpeed(f, *p.unit, f.build.stats().speed) * f.heroMoveMultiplier()) / TickRate);
    if (p.dash)
    {
        if (p.dash % 2 == 0) f.show(Visual::Dash, p.position, p.casting, 0, 12, p.heading);
        p.landed = --p.dash == 0;
    }
    p.position += velocity;
    f.world.resolve(p.position, Player::Radius, velocity);
    p.stride += (p.position - p.previous).norm();
}

Pointf Game::spawnPoint(float angle, float distance) const
{
    const auto player = fight_.player.position;
    auto offset = polar(angle) * distance;
    // Reflect the approach, rather than clamping a spawn onto the player at an edge.
    if (std::abs(player.x + offset.x) > fight_.world.extent() - 36) offset.x *= -1;
    if (std::abs(player.y + offset.y) > fight_.world.extent() - 36) offset.y *= -1;
    return fight_.world.arrival(player, player + offset);
}

bool Game::spawn(Kind kind, Pointf position, Sect sect, Posting post, bool pursuer)
{
    auto& f = fight_;
    // Even a saturated field has room for all scheduled fights and an active trial.
    constexpr int longest = std::ranges::max(Stages, {}, &StageInfo::seconds).seconds;
    constexpr int champions = (longest-ChampionCutoff)/ChampionInterval;
    constexpr int elites = 1 + (longest-FirstElite-1)/eliteInterval(Tier::Abyss);
    const int hidden = canMeetFengGuards(f.expedition) ? FengGuardCount : int(f.world.hiddenSite().has_value());
    const bool callingStars = f.secretFound && f.expedition.stage == Stage::Bamboo && starsCalled_ < StarCount-1;
    const int reserve = 3 + 1 + 1 + champions + elites + hidden + (callingStars && kind != Kind::Star ? 36 : 0);
    if (!isStrong(kind) && f.crowd.enemies.size() >= Crowd::Capacity-reserve) return false;
    assert(f.crowd.enemies.size() < Crowd::Capacity);
    const auto& tier = Tiers[id(f.expedition.tier)];
    const auto& type = Types[id(kind)];
    const int stage = id(f.expedition.stage);
    const float progress = std::min(1.f, float(f.frame) / ticks(float(bossTime())));
    const bool boss = kind == Kind::Boss;
    // Start fair at 0:00 so even higher tiers give room to build, then ramp aggressively into real mid/late DPS walls.
    const float earlyEase = std::lerp(.65f, 1.f, std::min(1.f, progress * 3.5f));
    const float strength = (1.f + (tier.health - 1.f) * earlyEase) * (1.f + stage * .08f);
    const float p2 = progress * progress;
    const float p3 = p2 * progress;
    const float base = 32.f + progress * 125.f + p2 * (340.f + 95.f * id(f.expedition.tier)) + p3 * 460.f;
    const float lordHealth = 68000.f + stage * 12000.f;
    const float health = boss ? lordHealth : kind == Kind::HiddenBoss ? std::max(120000.f, lordHealth * 1.2f) :
        kind == Kind::Champion ? 2200.f + 19000.f * p2 + 5200.f * progress : base * type.health;
    const int hp = int(strength * (kind == Kind::FengGuard ? std::max(26000.f, health) : health));
    const float lateSurge = f.record.seconds >= crossover(f.expedition.stage) ? 14.f : 0.f;
    const float pace = (86.f + progress * 68.f + stage * 3.f + lateSurge) * tier.speed * type.speed;
    const int power = std::max(1, int((type.power * 1.15f + stage * 1.5f + progress * 11.f + p2 * 8.f) * tier.damage));
    const int serial = ++nextSerial_;
    const auto look = boss ? f.catalog.bosses[stage] : hiddenOpponent(kind) ? f.catalog.hiddenBosses[stage] :
        kind == Kind::Star ? f.catalog.stars[starsCalled_] :
        roster_.draw(sect, kind, f.random, post.captain == serial);
    f.world.resolve(position, type.size, {});
    f.spawn({.position = position, .serial = serial, .kind = kind,
        .radius = type.size, .speed = pace, .power = power,
        .cooldown = kind == Kind::Champion ? 40 : 38 + serial % 58, .sect = sect, .post = post, .pursuer = pursuer}, hp, look);
    return true;
}

void Game::squad(Sect sect, Pointf position, int count, Squad ranks, const Room* hall)
{
    const auto forward = direction((hall ? hall->center : fight_.player.position) - position);
    // A clear approach for the captain can still leave a wing beyond a bend.
    const auto stationPoint = [&](Pointf offset) {
        return fight_.world.arrival(fight_.player.position, position + formationOffset(forward, offset));
    };
    const int captain = nextSerial_ + 1;
    // Captains precede their escorts and stable compaction keeps a detachment
    // together. Orders never retain a vector index or a recycled battle slot.
    for (int i = 0; i < count; ++i)
    {
        const auto kind = !i ? ranks.leader : i <= 2 ? ranks.wings : ranks.line;
        if (sect == Sect::Count)
        {
            // Unaligned fighters arrive across a loose front with no command links.
            const auto lateral = (i - (count-1)*.5f) * 41;
            const float depth = float(fight_.random.nextInt(ChessRngStream::EnemyLineup, 110));
            spawn(kind, stationPoint({lateral, depth}), sect);
            continue;
        }
        const auto slot = station(Sects[id(sect)].formation, i);
        // A wide formation would put the wings inside a hall or across its walls.
        // Muster in pairs outside the gate, then open out as the terrain allows.
        const auto entry = hall && i ? Pointf{i%2 ? -20.f : 20.f, 42.f * ((i+1)/2)} : slot;
        spawn(kind, stationPoint(entry), sect, {captain, slot});
    }
}

Sect Game::localFaction() const
{
    const auto& f = fight_;
    if (trial_.remaining) return garrison(f.expedition.stage, trial_.source);
    if (const auto* site = f.world.outpost(f.player.position, 495)) return site->sect;
    if (const auto* camp = f.world.localCamp(f.player.position)) return camp->sect;
    return Sect::Count;
}

void Game::advanceBands(float progress)
{
    auto& f = fight_;
    const auto tier = id(f.expedition.tier);
    auto roll = [&](int n) { return f.random.nextInt(ChessRngStream::EnemyLineup, n); };
    nextBand_ += ticks((5.4f - progress * 2.6f) / std::sqrt(Tiers[tier].density));
    const int rows = 3 + int(progress * 3);
    const int count = 7 + 2 * (int(2.5f * progress) + tier / 2);
    const int flanks = !bossArrived() && (progress > .33f || trial_.remaining) ? 2 : 1;
    const float entry = roll(3) ? roll(65536) * (Tau / 65536) :
        float(f.player.heading.getAngle()) + (roll(128) - 64) * .01f;
    const auto local = localFaction();
    for (int side = 0; side < flanks; ++side)
    {
        const float bearing = entry + side * (Tau * .5f + .35f);
        const auto sect = !side && local != Sect::Count ? local :
            reinforcements(f.expedition, f.record.seconds, roll(100));
        for (int row = 0; row < rows; ++row)
        {
            const float angle = bearing + ((row+1)%3 - 1) * count * .065f;
            const float distance = 570.f + std::abs(std::cos(angle))*154.f + (row/3)*180;
            const auto leader = sect == Sect::Count ? Kind::Echo : row ? Kind::Foot : Sects[id(sect)].drill().point;
            squad(sect, spawnPoint(angle, distance), count, {leader});
        }
    }
}

void Game::ambush()
{
    auto& f = fight_;
    const auto stage = f.expedition.stage;
    ambushUntil_ = f.frame + ticks(6);
    const int count = 14 + wave() * 4 + id(f.expedition.tier) * 5;
    const float offset = f.random.nextInt(ChessRngStream::EnemyLineup, 65536) * (Tau / 65536);
    const auto host = Territories[id(stage)].home;
    if (notice() != Notice::Champion) notify(Notice::Ambush, host);
    // Four approaches leave diagonal exits. The rear ranks enter later,
    // maintaining the wave budget without dropping a solid ring on the player.
    int remaining = 4 * count;
    for (int i = 0; remaining; ++i)
    {
        const float angle = offset + Tau * (i%4) / 4 + (i/4%2 ? .28f : 0.f);
        const auto sect = i < 4 ? host :
            reinforcements(f.expedition, f.record.seconds, f.random.nextInt(ChessRngStream::EnemyLineup, 100));
        const int size = std::min(remaining, 12);
        const auto point = sect == Sect::Count ? Kind::Runner : Sects[id(sect)].drill().point;
        squad(sect, spawnPoint(angle, 608.f + (i/4)*88), size, {point, Kind::Runner});
        remaining -= size;
    }
}

void Game::intercept()
{
    auto& f = fight_;
    const bool abyss = f.expedition.tier == Tier::Abyss;
    const int power = int((14 + id(f.expedition.stage)) * Tiers[id(f.expedition.tier)].damage);
    // Telegraph a line along the current heading. Both sides remain clear for a lateral dodge.
    // On Abyss, the back row strikes later to catch a fighter who doubles straight back.
    const auto& player = f.player;
    const int delay = ticks(abyss ? 1.06f : 1.24f);
    for (int row = abyss ? -1 : 0; row <= 3; ++row)
        f.hazard(player.position + player.heading * (126.f * row), 83.f,
            delay + (row < 0 ? 17 : 4 * row), power);
    notify(Notice::Intercept);
    nextIntercept_ = f.frame + ticks(abyss ? 13.f : f.expedition.tier == Tier::Veteran ? 21.f : 28.f);
}

void Game::battleEvents()
{
    auto& f = fight_;
    const auto stage = f.expedition.stage;
    const int tier = id(f.expedition.tier);
    const float progress = std::min(1.f, float(f.frame) / ticks(float(bossTime())));
    auto roll = [&](int n) { return f.random.nextInt(ChessRngStream::EnemyLineup, n); };
    auto angle = [&] { return roll(65536) * (Tau / 65536); };
    const auto host = Territories[id(stage)].home;
    if (f.frame == ticks(float(bossTime())))
    {
        spawn(Kind::Boss, spawnPoint(angle(), 430), host);
        notify(Notice::Boss);
    }
    if (nextEncounter() < bossTime() && f.frame == ticks(float(nextChampion_)))
    {
        const auto sect = championSect(f.expedition, nextChampion_);
        spawn(Kind::Champion, spawnPoint(angle(), 416), sect);
        nextChampion_ += ChampionInterval;
        notify(Notice::Champion, sect);
    }
    if (f.frame == nextElite_ && !bossArrived())
    {
        const int interval = eliteInterval(f.expedition.tier);
        nextElite_ += ticks(float(interval));
        const auto local = localFaction();
        const auto order = arrivalOrder(f.expedition);
        const int number = (f.record.seconds - FirstElite) / interval;
        const auto sect = local != Sect::Count ? local : order[number % order.size()];
        const auto& drill = Sects[id(sect)].drill();
        squad(sect, spawnPoint(angle(), 680), 7 + 2 * (tier/2), {Kind::Elite, drill.escort});
        notify(Notice::Elite, sect);
    }
    if ((tier >= id(Tier::Veteran) || (tier >= id(Tier::Normal) && progress >= .55f)) && f.frame >= nextIntercept_ && !bossArrived()) intercept();
    if (f.frame % 8 == 0)
    {
        if (const auto* site = f.world.alert(f.player.position))
        {
            const auto* hall = site->room < 0 ? nullptr : &f.world.rooms()[site->room];
            squad(site->sect, f.world.muster(*site, f.player.position), 5 + 2 * (tier/2),
                {Sects[id(site->sect)].drill().point}, hall);
        }
        if (const auto* camp = f.world.enterCamp(f.player.position))
        {
            const auto& drill = Sects[id(camp->sect)].drill();
            squad(camp->sect, camp->position, 7 + tier*2, {drill.point, drill.escort, Kind::Guard});
        }
    }
    if (f.frame == nextBand_) advanceBands(progress);
    if (f.frame % ticks(30) == 0 && !bossArrived()) ambush();
    if (f.frame == ticks(float(crossover(stage)))) notify(Notice::Crossover);
    if (f.frame == nextHazard_)
    {
        nextHazard_ += ticks(stage == Stage::Sanctum ? 5.f : 10.f);
        const int number = stage == Stage::Snow || stage == Stage::Sanctum ? 4 : 2;
        for (int i = 0; i < number; ++i)
        {
            if (stage == Stage::Peach)
            {
                const auto inward = polar(angle());
                f.shoot(f.player.position - inward * 450, inward * 265, int(17 * Tiers[tier].damage));
            }
            else
                f.hazard(f.player.position + polar(angle()) * (i * 70), 84.f + id(stage) * 5, 62 + i * 11,
                    int((18 + id(stage) * 2) * Tiers[tier].damage), stage == Stage::Bamboo ? BattleStatusKind::Poison :
                    stage == Stage::Snow ? BattleStatusKind::Bleed : BattleStatusKind::Count);
        }
    }
    const float surge = f.frame < ambushUntil_ || trial_.remaining ? 1.8f : 1.f;
    const float pressure = bossArrived() ? .7f : 1.f;
    const float perSecond = (4.4f + 17 * progress + 13 * progress * progress) * Tiers[tier].density;
    spawnCredit_ += perSecond * pressure * surge / TickRate;
    while (spawnCredit_ >= 1)
    {
        --spawnCredit_;
        const auto sect = reinforcements(f.expedition, f.record.seconds, roll(100));
        const auto kind = recruit(sect, roll(100), progress);
        const float bearing = f.frame > ticks(20) && roll(4) == 0 ?
            float(f.player.heading.getAngle()) + (roll(121)-60)*.012f : angle();
        const float distance = std::lerp(562.f, 830.f, std::min(1.f, f.frame / float(ticks(6))));
        spawn(kind, spawnPoint(bearing, distance + roll(160)), sect);
        // Extra pursuers cut off the escape route. They count toward kills and settlement
        // but never supply jade, medicine or chests that would accelerate the build.
        pressureCredit_ += SpawnBonus * f.expedition.pressure;
        if (pressureCredit_ >= 100)
        {
            pressureCredit_ -= 100;
            const float ahead = float(f.player.heading.getAngle()) + (roll(161)-80)*.013f;
            spawn(recruit(sect, roll(100), progress), spawnPoint(ahead, 550.f + roll(170)), sect, {}, true);
        }
    }
}

void Game::signature(const Enemy& boss, Pointf aim)
{
    auto& f = fight_;
    const auto origin = f.player.position;
    const auto forward = f.player.heading;
    const auto across = perpendicular(forward);
    const int power = boss.power;
    const int phase = boss.phase;
    switch (f.expedition.stage)
    {
    case Stage::Bamboo:
        // A pair of winding venom trails meet twice, leaving pockets of safe ground between them.
        for (int i = -2; i <= 7; ++i)
        {
            const float bend = 137 * std::sin(i * .94f);
            for (int side : {-1, 1})
                f.hazard(origin + forward * (i * 68) + across * (side * bend), 64, 55 + (i + 2) * 6, power, BattleStatusKind::Poison);
        }
        break;
    case Stage::Peach:
        // Concentric flute notes travel at different speeds, with a rotating rest in each measure.
        for (int layer = 0; layer < 2 + phase; ++layer)
        {
            const int count = 16 + 2 * phase;
            for (int i = 2; i < count; ++i)
                f.shoot(boss.position, polar(bossPattern_ * .65f + layer * .32f + i * Tau / count)
                    * (154 + 41 * layer), power);
        }
        break;
    case Stage::Summit:
        // Parallel swords force a lateral dodge, followed by a cavalry charge across the gap.
        for (int side : {-1, 1})
        {
            auto slant = aim;
            slant.rotate(side * .42f);
            for (int i = -4; i <= 4; ++i) f.hazard(origin + slant * (i * 82), 51, 53 + side * 9, power);
            for (int i = 0; i < 3 + phase; ++i)
                spawn(Kind::Rider, spawnPoint(float(aim.getAngle()) + side * (1.2f + .16f * i), 480), Territories[id(Stage::Summit)].home);
        }
        break;
    case Stage::Snow:
        // A falling blade fans out across the old position before the return stroke lands ahead.
        for (int row = 0; row < 2 + phase; ++row)
            for (int i = -3; i <= 3; ++i)
                f.hazard(origin + across * (i * 95) + forward * (row * 159), 62, 48 + row * 23 + std::abs(i) * 5, power,
                    BattleStatusKind::Bleed);
        break;
    case Stage::Sanctum:
        // The outer kiln lights before the core. Two openings stay clear until the eruption.
        for (int i = 0; i < 14; ++i)
            if (i % 7) f.hazard(origin + polar(Tau * i / 14 + bossPattern_ * .57f) * 221, 68, 56, power);
        f.hazard(origin, 155, 87, power);
        for (int i = 0; i < 12; ++i)
            f.shoot(boss.position, polar(Tau * i / 12 + bossPattern_ * .38f) * 217, power);
        break;
    case Stage::Palace:
        // Needle curtains cross from alternating sides. Leave one lane open in each group of six.
        for (int side : {-1, 1})
            for (int i = -9; i <= 9; ++i)
            {
                if ((i + bossPattern_ + side) % 6 == 0) continue;
                f.shoot(origin + across * (side * 504) + forward * (i * 54 + 114),
                    across * (-side * (226 + phase * 25)) + forward * (side * 22), power);
            }
        break;
    case Stage::Pass:
        // A staggered cavalry charge splits around a moving safe lane.
        for (int side : {-1, 1})
            for (int row = -3; row <= 3; ++row)
            {
                if (row == (bossPattern_ % 3) - 1) continue;
                const auto mark = origin + forward * (row * 108.f) + across * (side * 115.f);
                f.hazard(mark, 69, 53 + side*12 + row*3, power);
                if (row % 2 == 0)
                    spawn(Kind::Rider, spawnPoint(float(aim.getAngle()) + side*1.57f + row*.24f, 495), Territories[id(Stage::Pass)].home);
            }
        break;
    case Stage::Temple:
        for (int ring = 3; ring > 0; --ring)
            for (int i = 1; i < 6; ++i)
            {
                const float angle = Tau * (i + bossPattern_ + ring*.5f) / 6;
                f.hazard(origin + polar(angle) * (ring * 102.f), 81, 54 + (3-ring)*24, power);
            }
        f.hazard(origin, 85, 126, power);
        break;
    case Stage::Count: std::unreachable();
    }
}

void Game::bossAttack(Enemy& boss, Pointf aim)
{
    auto& f = fight_;
    const int stage = id(f.expedition.stage);
    const bool enraged = boss.phase == 2;
    const int pattern = (bossPattern_++ + stage) % 3;
    if (boss.unit->invincible || pattern == 0 || bossPattern_ == 1)
        signature(boss, aim);
    else if (pattern == 1)
    {
        const int shots = 12 + stage * 2;
        for (int i = 0; i < shots; ++i)
            f.shoot(boss.position, polar(Tau * i / shots + bossPattern_ * .31f) * 238, boss.power);
    }
    else
    {
        boss.windUp(aim, 42);
    }
    if (enraged || stage == id(Stage::Palace))
        for (int i : {-1, 0, 1})
        {
            auto direction = aim;
            f.shoot(boss.position, direction.rotate(i * .24f) * 276, boss.power);
        }
    boss.cooldown = (enraged ? 78 : 104) - id(f.expedition.tier) * 7;
}

void Game::starFormation(Enemy& leader)
{
    auto& f = fight_;
    const int target = starTarget(leader.phase);
    if (f.starsDefeated == target) return;
    leader.unit->invincible = std::max(leader.unit->invincible, 2);
    // Count only successful arrivals. A packed battlefield can delay a rank
    // without losing a star or consuming a scheduled officer's slot.
    while (starsCalled_ < target)
    {
        const auto position = spawnPoint(starsCalled_*Tau/36, 386 + 52*(starsCalled_%3));
        if (!spawn(Kind::Star, position, Sect::Count, {}, true)) break;
        ++starsCalled_;
    }
}

void Game::towerGate(Enemy& keeper)
{
    auto& f = fight_;
    auto& gate = *f.tower;
    const auto player = f.player.position;
    const auto touched = [&](Pointf point) {
        return lengthSquared(point-player) <= TowerGate::Touch*TowerGate::Touch;
    };
    // Keep the entire puzzle in reach if the fight moves to another room.
    if (lengthSquared(player-gate.door) > 420*420) gate.place(f.world, player);
    if (gate.hasKey() && touched(gate.door))
    {
        f.playerCue(BattleCommonVfx::CuePositive);
        f.show(Visual::Flash, gate.door, Art::Count, 135, 24);
        f.tower.reset();
        return;
    }
    keeper.unit->invincible = std::max(keeper.unit->invincible, 2);
    if (gate.hasKey()) return;
    for (int i = 0; i < int(gate.keys.size()); ++i)
    {
        if (gate.taken[i] || !touched(gate.keys[i])) continue;
        gate.taken[i] = true;
        if (gate.hasKey()) f.playerCue(BattleCommonVfx::CuePositive);
        else f.hazard(gate.keys[i], 98, 42, keeper.power, BattleStatusKind::Bleed);
        break;
    }
}

void Game::hiddenAttack(Enemy& e, Pointf aim)
{
    auto& f = fight_;
    const auto center = f.player.position;
    const auto across = perpendicular(aim);
    const int tier = id(f.expedition.tier);
    const int turn = e.pattern;
    const auto fan = [&](int wings, float spacing, float speed) {
        for (int i = -wings; i <= wings; ++i)
            f.shoot(e.position, Pointf(aim).rotate(i*spacing)*speed, e.power);
    };
    switch (f.expedition.stage)
    {
    case Stage::Bamboo:
    {
        // Borrow the actual champion moves, cycling through every style learned so far.
        championAttack(e, aim, StarStyles[e.phase - turn%(e.phase+1)]);
        f.hazard(center + f.player.heading*128, 88, 42, e.power);
        e.cooldown = 97 - 6*e.phase - 4*tier;
        return;
    }
    case Stage::Summit:
    {
        for (int side : {-1,1})
            for (int i = -1; i <= 1; ++i)
                f.hazard(center+across*(side*128)+aim*(i*104), 59,
                    (side == (turn%2 ? 1 : -1) ? 32 : 56) - e.phase*3, e.power);
        e.windUp(aim, 48 - 6*e.phase);
        // The ground shock picks its target at the end of the wind-up.
        f.hazard(center, 68, 32-3*e.phase, e.power);
        f.hazard(center+f.player.heading*110, 68, 49-3*e.phase, e.power);
        e.cooldown = 112 - 9*e.phase - tier*4;
        break;
    }
    case Stage::Sanctum:
    {
        const int climb = e.phase/4;
        f.hazard(center, 81, 49-3*climb, e.power, BattleStatusKind::Bleed);
        fan(2+climb, .29f, 252+climb*24.f);
        // Crossed rows of needles leave a moving seam to reach the next key.
        for (int side : {-1,1})
            for (int i = -2-climb; i <= 2+climb; ++i)
            {
                if (i == (turn+side+3)%3-1) continue;
                f.shoot(center + across*(side*381) + aim*(i*75), across*(-side*(206+climb*25)), e.power);
            }
        e.cooldown = 99 - 9*climb - 4*tier;
        break;
    }
    case Stage::Pass:
        // Each capture shortens the warning and adds another pair of arrows.
        e.windUp(aim, 54 - 4*e.phase);
        fan(1+e.phase, .24f, 230+e.phase*16.f);
        for (int side : {-1,1})
            for (int i = 0; i <= e.phase/2; ++i)
                f.hazard(center+aim*(100*i-100)+across*(side*141), 64,
                    64-4*e.phase+10*i, e.power, BattleStatusKind::Bleed);
        e.cooldown = 123 - 7*e.phase - 3*tier;
        break;
    default: std::unreachable();
    }
    ++e.pattern;
}

void Game::eliteAttack(Enemy& e, Pointf aim)
{
    auto& f = fight_;
    const auto center = f.player.position;
    const auto across = perpendicular(aim);
    ++e.pattern;
    switch (e.faction().formation)
    {
    case Formation::Serpent:
        for (int i = 0; i < 3; ++i)
            f.hazard(center + f.player.heading * (96 * i), 65, 51 + 11 * i, e.power, BattleStatusKind::Poison);
        break;
    case Formation::Fan:
        e.windUp(aim, 34);
        break;
    case Formation::Wedge:
        for (int side : {-1, 1}) f.hazard(center + across * (side * 134), 61, 38, e.power);
        e.windUp(aim, 46);
        break;
    case Formation::Pincer:
        for (int side : {-1, 1})
            for (int i : {-1, 1})
                f.hazard(center + across * (side * 101) + aim * (i * 55), 74,
                    side == (e.pattern % 2 ? 1 : -1) ? 45 : 68, e.power, BattleStatusKind::Bleed);
        break;
    case Formation::Wall:
        for (int side : {-1, 1}) f.hazard(center + across * (side * 143), 74, 44, e.power);
        f.hazard(center, 122, 76, e.power);
        break;
    case Formation::Cross:
        e.windUp(aim, e.charges() ? 38 : 30);
        break;
    case Formation::Count: std::unreachable();
    }
    e.cooldown = 132 - 7 * id(f.expedition.tier);
}

void Game::championAttack(Enemy& e, Pointf aim, ChampionStyle style)
{
    auto& f = fight_;
    const bool furious = e.unit->vitals.hp * 2 < e.unit->vitals.maxHp;
    const float angle = e.pattern++ * .62f;
    const auto center = f.player.position;
    if (style == ChampionStyle::Sword)
    {
        // Parallel slashes leave the center free just long enough for a delayed lunge.
        for (int side : {-1,1})
            for (int i = -1; i <= (furious ? 2 : 1); ++i)
                f.hazard(center + perpendicular(aim)*(side*126) + aim*(i*94), 53, 46+i*6, e.power);
        e.windUp(aim, furious ? 32 : 43);
    }
    else if (style == ChampionStyle::Needles)
    {
        // Rotate a missing pair of needles so the safe passage changes each volley.
        const int count = furious ? 16 : 12;
        for (int j = 0; j < (furious ? 2 : 1); ++j)
            for (int i = 2; i < count; ++i)
                f.shoot(e.position, polar(i*Tau/count+angle+j*.23f)*(185+j*58), e.power);
    }
    else
    {
        for (int i = 1; i < 8; ++i)
            f.hazard(center + polar(angle + i*Tau/8)*170, 61, 56, e.power);
        f.hazard(center, furious ? 146.f : 114.f, 83, e.power);
        if (furious) f.hazard(center + f.player.heading * 260, 79, 103, e.power);
    }
    e.cooldown = (furious ? 104 : 132) - 8*id(f.expedition.tier);
}

void Game::advanceCrowd()
{
    auto& f = fight_;
    const auto player = f.player.position;
    f.crowd.index(player);
    auto& enemies = f.crowd.enemies;
    // A boss may summon riders. Combat reserves the entire bounded crowd, and reinforcements
    // enter the spatial index after their summoner has finished moving.
    const int present = int(enemies.size());
    March march;
    for (int i = 0; i < present; ++i)
    {
        auto& e = enemies[i];
        e.previous = e.position;
        e.previousStride = e.stride;
        if (e.flash) --e.flash;
        if (e.unit->vitals.hp <= 0 || e.unit->controlled())
        {
            // Preserve the group until fatalities resolves the captain's death.
            if (e.captain()) march = {e.serial, e.position, direction(player - e.position), 1};
            continue;
        }
        if (e.cooldown) --e.cooldown;
        if (e.kind == Kind::HiddenBoss)
        {
            if (f.expedition.stage == Stage::Bamboo) starFormation(e);
            if (f.tower) towerGate(e);
        }
        const auto offset = player - e.position;
        const float d2 = lengthSquared(offset);
        if (d2 > 1310 * 1310)
        {
            // Return stragglers beyond the visible area. Elites keep their damage and identity.
            e.position = spawnPoint(f.random.nextInt(ChessRngStream::EnemyLineup, 4096) * (Tau / 4096), 870);
            f.world.resolve(e.position, e.radius, {});
            e.previous = e.position;
            e.post = {};
            e.charging = e.winding = 0;
            continue;
        }

        const auto aim = direction(offset);
        float speed = moveSpeed(f, *e.unit, e.speed);
        if (e.kind == Kind::Boss)
        {
            speed += 24 + std::min(180, (f.record.seconds - bossTime()) * 4);
            if (e.cooldown == 0 && d2 < 650 * 650) bossAttack(e, aim);
        }
        else if (e.kind == Kind::HiddenBoss)
        {
            speed += 52;
            if (!e.cooldown && d2 < 690*690) hiddenAttack(e, aim);
            if (f.expedition.stage == Stage::Summit && e.winding == 1)
            {
                // Lock in the third punch after both jabs. The warning stays put once drawn.
                const bool ninth = e.pattern%3 == 0;
                f.hazard(player, ninth ? 196.f : 112.f, 35-2*e.phase, e.power*(ninth ? 3 : 2));
            }
            if (d2 < 188*188) speed *= .40f;
        }
        else if (e.kind == Kind::FengGuard)
        {
            if (f.fengShielded()) e.unit->invincible = std::max(e.unit->invincible, 2);
            if (!e.cooldown && d2 < 410*410)
            {
                e.windUp(aim, f.fengPatched ? 54 : 44);
                e.cooldown = FengChargeInterval * FengGuardCount;
            }
            if (d2 < 215*215) speed *= .2f;
        }
        else if (e.kind == Kind::Champion)
        {
            if (!e.cooldown && d2 < 585*585) championAttack(e, aim, e.faction().style);
            if (e.faction().style != ChampionStyle::Sword && d2 < 210*210) speed *= .52f;
        }
        else if (e.kind == Kind::Elite)
        {
            const auto form = e.faction().formation;
            const bool closing = form == Formation::Wedge || (form == Formation::Cross && e.pattern % 2);
            const float reach = closing ? 300.f : 465.f;
            if (!e.cooldown && d2 < reach * reach) eliteAttack(e, aim);
            if (form == Formation::Fan && d2 < 280 * 280) speed *= .38f;
        }
        else if (e.kind == Kind::Archer || e.kind == Kind::Keeper)
        {
            if (d2 < 480 * 480 && !e.cooldown)
            {
                e.windUp(aim, 28);
                e.cooldown = e.kind == Kind::Keeper ? 88 : 132 + e.serial % 52;
            }
            if (e.kind == Kind::Archer && d2 < 310 * 310) speed *= .2f;
        }
        else if (e.charges() && d2 < 385 * 385 && !e.cooldown)
        {
            e.windUp(aim, 30);
            e.cooldown = e.kind == Kind::Duelist ? 104 : 148;
        }

        const auto target = e.post.captain ? march.goal(e, player, aim, d2, f.frame, speed) : player;
        auto delta = f.world.pursuit(e.position, target) * (speed / TickRate);
        if (e.winding)
        {
            delta = {};
            if (--e.winding == 0)
            {
                if (e.charges()) e.charging = e.chargeLength();
                else
                {
                    const int spread = e.volleySpread();
                    for (int shot = -spread; shot <= spread; ++shot)
                        f.shoot(e.position, e.shotDirection(shot) * 260, e.power);
                }
            }
        }
        const bool fengCharge = e.kind == Kind::FengGuard && e.charging && !f.fengPatched;
        if (e.charging)
        {
            --e.charging;
            delta = e.aim * Enemy::ChargeStep;
            if (f.world.wallAt(e.position + delta, e.radius))
            {
                e.charging = 0;
                f.show(Visual::Impact, e.position, Art::Count, 25, 12);
                delta = {};
            }
        }
        else
        {
            auto repulsion = f.crowd.separation(i);
            if (lengthSquared(repulsion) > 16) repulsion.normXYTo(4);
            delta += repulsion * (e.strong() ? .15f : .85f);
            delta += e.momentum;
        }
        e.momentum *= .80f;
        e.position += delta;
        f.world.resolve(e.position, e.radius, delta);
        e.stride += (e.position - e.previous).norm();
        const float reach = Player::Radius + e.radius;
        const int power = fengCharge ? FengChargePower : e.power;
        if (lengthSquared(e.position - player) < reach * reach && f.wound(power, Counter::Edge))
            e.momentum = -aim * 9;
    }
    f.crowd.index(player);
}

void Game::fatalities()
{
    auto& f = fight_;
    auto& enemies = f.crowd.enemies;
    for (;;)
    {
        explosions_.clear();
        venomBursts_.clear();
        int waves{};
        int warcries{};
        int fallenCaptain{};
        for (auto& e : enemies)
        {
            if (e.unit->vitals.hp > 0)
            {
                if (fallenCaptain && fallenCaptain == e.post.captain) f.rout(e);
                continue;
            }
            if (e.captain()) fallenCaptain = e.serial;
            ++f.record.kills;
            if (e.diedPoisoned)
            {
                ++f.record.venomKills;
                if (f.expedition.hero == Hero::Healer)
                {
                    venomBursts_.push_back(e.position);
                    f.onHealerVenomKill();
                }
            }
            if (f.expedition.hero == Hero::Beggar && f.onBeggarKill()) ++warcries;
            f.knockAway(e);
            if (!e.pursuer && (e.kind != Kind::Echo || e.serial % 4 == 0))
                f.drop(e.position, Loot::Jade, e.strong() ? 16 : e.kind == Kind::Guard ? 3 : 1);
            if (e.strong()) f.onStrongKill();
            if (e.kind == Kind::Boss)
            {
                f.syncRecord();
                outcome_ = Outcome::Victory;
                continue;
            }
            if (e.kind == Kind::Keeper)
            {
                f.record.recovered = true;
                f.record.finds.earlyPage = f.frame < ticks(ChampionInterval);
                f.record.treasure += 22;
                notify(Notice::Page);
            }
            if (e.kind == Kind::Champion)
            {
                ++f.record.champions;
                if (f.record.champions % 2) ++pendingEquipment_;
                else ++pendingChests_;
                absorb();
                notify(Notice::ChampionDown);
            }
            if (e.kind == Kind::Duelist) ++trial_.progress;
            if (e.kind == Kind::Star) ++f.starsDefeated;
            if (e.kind == Kind::HiddenBoss || (e.kind == Kind::FengGuard && ++f.record.fengGuardsDefeated == FengGuardCount))
            {
                if (e.kind == Kind::HiddenBoss) f.record.hiddenVictory = HiddenFights[id(f.expedition.stage)].feat;
                ++pendingEquipment_;
                absorb();
                notify(e.kind == Kind::FengGuard ? Notice::FengDefeated : Notice::HiddenVictory);
            }
            if (e.strong() && f.build.has(Trait::Duelist)) f.restore(12);
            if (e.diedPoisoned && f.build.pieces(Suit::Venom) == 3) f.spill(e.position, Art::Venom);
            if (e.chilled() && f.build.has(Relic::IceWine)) f.spill(e.position, Art::Flames);
            if (f.build.has(Relic::Signet) && f.record.kills % 40 == 0) ++waves;
            if (f.build.has(Relic::Blade) && f.record.kills % 20 == 0) f.restore(3);
            if (f.build.has(Relic::Fire) && f.record.kills % 5 == 0) explosions_.push_back(e.position);
            if (e.pursuer || e.kind == Kind::Echo || e.kind == Kind::Champion ||
                e.kind == Kind::Duelist || hiddenOpponent(e.kind)) continue;
            const int roll = f.random.nextInt(ChessRngStream::Shop, 10000);
            if (e.strong() || roll < 10 * f.build.stats().fortune) f.drop(e.position, Loot::Chest, 1);
            else if (roll < 29) f.drop(e.position, Loot::Magnet, 1);
            else if (roll < 76) f.drop(e.position, Loot::Medicine, 14);
            else if (roll < 180) f.drop(e.position, Loot::Coin, 2);
        }
        std::erase_if(enemies, [&](const Enemy& e) {
            if (e.unit->vitals.hp > 0) return false;
            f.battle.retire(*e.unit);
            return true;
        });
        if (!waves && explosions_.empty() && venomBursts_.empty() && !warcries) break;
        f.crowd.index(f.player.position);
        for (int i = 0; i < waves; ++i) f.shockwave();
        for (auto center : explosions_) f.explode(center);
        for (auto center : venomBursts_) f.healerVenomSpread(center);
        for (int i = 0; i < warcries; ++i) f.beggarWarcry();
    }
}

void Game::absorb()
{
    for (auto& drop : fight_.loot)
        if (drop.kind == Loot::Jade) drop.pulled = true;
}

void Game::collect()
{
    auto& f = fight_;
    auto& player = f.player;
    if (f.build.has(Relic::Pearl) && f.frame % ticks(25) == 0) absorb();
    bool magnet{};
    for (auto& drop : f.loot)
    {
        drop.previous = drop.position;
        const auto delta = player.position - drop.position;
        const float d2 = lengthSquared(delta);
        const float radius = f.build.stats().magnet;
        if (!drop.pulled && d2 > radius * radius) continue;
        drop.pulled = true;
        const float speed = std::max(11.f, std::sqrt(d2) * .10f);
        if (d2 > (speed + 15) * (speed + 15))
        {
            drop.position += direction(delta) * speed;
            continue;
        }
        switch (drop.kind)
        {
        case Loot::Jade:
            player.xp += drop.value * f.build.stats().experience;
            if (f.build.has(Relic::Horse) && (horseJade_ += drop.value) >= 40)
            {
                horseJade_ %= 40;
                player.dashDelay = 0;
            }
            break;
        case Loot::Medicine: f.medicine(drop.value); break;
        case Loot::Magnet: magnet = true; break;
        case Loot::Coin: f.record.treasure += drop.value; break;
        case Loot::Chest: pendingChests_ += drop.value; break;
        }
        drop.value = 0;
    }
    std::erase_if(f.loot, [](const auto& item) { return !item.value; });
    if (magnet) absorb();
}

void Game::startTrial(Source source)
{
    assert(!trial_.remaining && isChallenge(source));
    trial_ = {fight_.player.position, Trial::Duration, 0, source};
    const auto sect = garrison(fight_.expedition.stage, source);
    if (fight_.expedition.stage == Stage::Sanctum) legendProgress_ = 0;
    if (source == Source::Sword)
    {
        trial_.remaining = ticks(22);
        for (int i = 0; i < 3; ++i) spawn(Kind::Duelist, spawnPoint(i*Tau/3, 255), sect);
    }
    else if (source == Source::Bell)
    {
        trial_.remaining = ticks(13);
        const float angle = float(fight_.player.heading.getAngle());
        for (int i = 0; i < 3; ++i)
            trial_.seals[i] = spawnPoint(angle + i*Tau/3, 212);
    }
    for (int side : {-1, 1})
        squad(sect, spawnPoint(side*Tau/4, 480), 4, {Kind::Runner, Kind::Runner, Kind::Runner});
}

void Game::updateTrial()
{
    if (!trial_.remaining) return;
    auto& f = fight_;
    const auto player = f.player.position;
    if ((trial_.source == Source::Bell && f.player.lastWound == f.frame)
        || (trial_.source == Source::Sword && (f.player.dash || f.player.landed))) trial_.clean = false;
    if (trial_.source == Source::Drum && lengthSquared(trial_.position - player) <= Trial::Radius * Trial::Radius)
    {
        ++trial_.progress;
        if (f.expedition.stage == Stage::Sanctum && belowPercent(f.player.unit->vitals.hp, f.build.stats().life, Balance::LowLife)) ++legendProgress_;
    }
    if (trial_.source == Source::Bell)
    {
        if (trial_.remaining % ticks(1.45f) == 0)
            fight_.hazard(player, 83, 48, int(18*Tiers[id(fight_.expedition.tier)].damage));
        if (lengthSquared(trial_.seals[trial_.progress] - player) <= Trial::Touch * Trial::Touch)
        {
            ++trial_.progress;
            fight_.playerCue(BattleCommonVfx::CuePositive);
            notify(Notice::Seal);
        }
    }
    --trial_.remaining;
    if (trial_.progress == trial_.goal())
    {
        notify(Notice::TrialWon);
        trial_.remaining = 0;
        ++fight_.record.trials;
        auto& finds = f.record.finds;
        if (trial_.source == Source::Drum) finds.wonDrum = true;
        if (trial_.source == Source::Sword) finds.wonSword = true;
        if (trial_.source == Source::Bell) finds.wonBell = true;
        if (f.expedition.stage == Stage::Pass && trial_.source == Source::Bell) legendProgress_ = f.returns;
        if (trial_.source != Source::Sword && f.expedition.legacy.nextArtifact() == Artifact::Compass &&
            !owns(Artifact::Compass))
        {
            if (finds.wonDrum && finds.wonBell) discover(Artifact::Compass);
            else notify(Notice::ArtifactClue);
        }
        ++pendingChests_;
        nextReward_ = std::min(nextReward_, f.frame);
        absorb();
    }
    else if (!trial_.remaining)
    {
        if (trial_.source == Source::Sword)
        {
            std::erase_if(f.crowd.enemies, [&](const Enemy& e) {
                if (e.kind != Kind::Duelist) return false;
                f.battle.retire(*e.unit);
                return true;
            });
            f.crowd.index(f.player.position);
        }
        notify(Notice::TrialLost);
    }
}

void Game::checkLegend()
{
    auto& f = fight_;
    if (f.world.shrineOpen()) return;
    const auto& p = f.player;
    const auto wonClean = [&](Source source) {
        return trial_.source == source && trial_.clean && trial_.progress == trial_.goal();
    };
    const auto sky = [&] { return f.world.climate(f.frame, p.position).sky; };
    bool solved{};
    switch (f.expedition.stage)
    {
    case Stage::Bamboo:
        if (lengthSquared(p.previous-p.position) > .001f ||
            f.world.surfaceAt(p.position) != Surface::Pond || sky() != Weather::Rain) legendProgress_ = 0;
        else solved = ++legendProgress_ >= ticks(2);
        break;
    case Stage::Peach: solved = wonClean(Source::Bell); break;
    case Stage::Summit: solved = wonClean(Source::Sword); break;
    case Stage::Snow:
        if (p.lastWound == f.frame || sky() != Weather::Snow) legendProgress_ = 0;
        else if (p.landed) solved = ++legendProgress_ >= 3;
        break;
    case Stage::Sanctum: solved = legendProgress_ >= ticks(3); break;
    case Stage::Palace: solved = f.record.recovered && f.record.evolved >= 2; break;
    case Stage::Pass: solved = legendProgress_ >= 3; break;
    case Stage::Temple: solved = f.record.finds.wonDrum && f.record.finds.wonSword && f.record.finds.wonBell; break;
    case Stage::Count: std::unreachable();
    }
    if (!solved) return;
    f.world.openShrine();
    f.playerCue(BattleCommonVfx::CuePositive);
    notify(Notice::ShrineOpen);
}

void Game::tick(Input input)
{
    if (outcome_ != Outcome::Playing || offer_) return;
    auto& f = fight_;
    ++f.frame;
    if (noticeTime_)
    {
        --noticeTime_;
        if (!noticeTime_) customNotice_.clear();
    }
    f.record.seconds = f.frame / TickRate;
    const bool revived = f.player.revived;
    f.manualAim = input.aim;
    f.beginStep();
    if (f.player.unit->alive)
    {
        move(input);
        f.world.routeTo(f.player.position);
        // Only a move already held when the button was pressed can be released.
        if (input.counter && !f.player.unit->controlled()) f.returnMove();
        battleEvents();
        seekHiddenFight();
        advanceCrowd();
        const bool patched = f.fengPatched;
        if (f.player.unit->alive) f.advance();
        if (!patched && f.fengPatched) notify(Notice::FengPatch);
    }
    if (!revived && f.player.revived)
    {
        f.record.finds.revived = true;
        notify(Notice::Revived);
    }
    if (f.player.lastWound == f.frame && bossArrived()) f.record.bossWounded = true;
    if (f.player.unit->vitals.hp <= 0)
    {
        f.syncRecord();
        outcome_ = Outcome::Defeat;
        return;
    }
    f.record.untouched = std::max(f.record.untouched, (f.frame - f.player.lastWound) / TickRate);
    if (f.frame % ticks(5) == 0)
    {
        int heal = f.build.stats().regeneration;
        if (const int breath = f.build.rank(InnerSkill::Breath); breath && f.player.unit->vitals.hp * 10 < f.build.stats().life * 4)
            heal += 4 * breath;
        f.restore(heal);
    }
    fatalities();
    if (outcome_ == Outcome::Victory)
    {
        awardTrophy();
        return;
    }
    collect();
    updateTrial();
    checkLegend();
    decide();
}
} // namespace KysChess::Swarm
