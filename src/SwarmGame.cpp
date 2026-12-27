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

struct Archetype
{
    float size;
    float health;
    float speed;
    int power;
};

constexpr std::array Types{
    Archetype{12, 1.f, 1.f, 9}, Archetype{10, .72f, 1.54f, 7}, Archetype{16, 2.4f, .76f, 16},
    Archetype{12, 1.f, .92f, 10}, Archetype{14, 1.35f, 1.06f, 14},
    Archetype{21, 11.f, .98f, 18}, Archetype{33, 1.f, 1.04f, 24}, Archetype{11, .46f, 1.22f, 5},
    Archetype{23, 34.f, 1.5f, 17}, Archetype{27, 1.f, 1.54f, 19}, Archetype{19, 8.4f, 1.32f, 14},
};
static_assert(Types.size() == id(Kind::Duelist) + 1);

float moveSpeed(const Combat& fight, const Battle::BattleRuntimeUnitRecord& unit, float base)
{
    // Keep the scene's fractional pace while using the engine's speed modifiers.
    if (unit.status.statuses.empty()) return base;
    return base * (.01f * Battle::effectAndAreaAdjustedSpeed(fight.battle.runtime(), unit.id, 100));
}
}

Game::Game(Expedition expedition, const Table<Perk, int>& perks, std::span<const int> heads,
    const Battle::BattleAttackTagConfig& tags, Techniques links) :
    fight_(expedition, perks, tags, std::move(links)), heads_(heads.begin(), heads.end())
{
    assert(!heads_.empty());
    shuffleHeads();
    nextElite_ = ticks(28);
    nextHazard_ = ticks(14);
    // Start within sight of the player and a chest. Later arrivals enter from beyond the camera.
    for (int i = 0; i < 12; ++i)
        spawn(Kind::Foot, polar(i * Tau / 12 + .21f) * (284 + (i % 3) * 74));
}

void Game::shuffleHeads()
{
    for (int i = int(heads_.size()) - 1; i > 0; --i)
        std::swap(heads_[i], heads_[fight_.random.nextInt(ChessRngStream::EnemyEquipment, i + 1)]);
    nextHead_ = 0;
}

int Game::experienceNeeded() const
{
    const int level = fight_.player.level;
    return 3 + level * 2 + (level * level * (level + 8)) / 65;
}

const Enemy* Game::boss() const
{
    if (!bossSerial_) return nullptr;
    for (const auto& e : fight_.crowd.enemies)
        if (e.serial == bossSerial_) return &e;
    return nullptr;
}

const Enemy* Game::champion() const
{
    const auto& enemies = fight_.crowd.enemies;
    const auto champion = std::ranges::find(enemies, Kind::Champion, &Enemy::kind);
    return champion == enemies.end() ? nullptr : &*champion;
}

int Game::championStyle(int second) const
{
    return int((fight_.expedition.seed + id(fight_.expedition.stage) + second/ChampionInterval) % Champions.size());
}

void Game::notify(Notice notice)
{
    // Collecting the guardian's chest can open a choice on the very same frame as the recovery.
    if (this->notice() == Notice::Page && (notice == Notice::Treasure || notice == Notice::Bank
        || notice == Notice::Power || notice == Notice::Rest || notice == Notice::Mastery)) return;
    notice_ = notice;
    noticeTime_ = ticks(2.4f);
}

bool Game::owns(Artifact item) const
{
    return fight_.expedition.legacy.owns(item) || (fight_.record.finds.artifacts & (1 << id(item)));
}

void Game::discover(Artifact item)
{
    if (owns(item)) return;
    fight_.record.finds.artifacts |= 1 << id(item);
    fight_.playerCue(BattleCommonVfx::CuePositive);
    notify(item == Artifact::Map ? Notice::Map : item == Artifact::Seal ? Notice::Courier : Notice::Compass);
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

void Game::visit(Source source)
{
    auto& f = fight_;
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
        offer_ = f.build.equipment(f.random, source, grade());
        return;
    case Source::Scroll:
        spawn(Kind::Keeper, spawnPoint(float(f.player.heading.getAngle()), 266));
        notify(Notice::Keeper);
        return;
    case Source::Spring:
        if (std::exchange(rested_, true))
        {
            f.medicine(f.build.stats().life / 4);
            absorb();
            notify(Notice::Rest);
            return;
        }
        break;
    case Source::Stele:
        if (!f.world.scroll().visited) notify(Notice::Clue);
        break;
    default: break;
    }
    offer_ = f.build.draw(f.random, source);
}

void Game::decide()
{
    auto& f = fight_;
    auto& player = f.player;
    if (player.xp >= experienceNeeded())
    {
        player.xp -= experienceNeeded();
        ++player.level;
        f.restore(2);
        const auto row = std::ranges::find(TraitLevels, player.level);
        offer_ = row == TraitLevels.end() ? f.build.draw(f.random, Source::Level) :
            f.build.traitChoice(f.random, int(row - TraitLevels.begin()));
    }
    else if (pendingEquipment_)
    {
        --pendingEquipment_;
        offer_ = f.build.equipment(f.random, Source::Arsenal, grade());
    }
    else if (pendingChests_)
    {
        --pendingChests_;
        offer_ = f.build.draw(f.random, Source::Chest);
    }
    else if (const auto found = f.world.visit(player.position, trial_.remaining > 0))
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
    return true;
}

bool Game::passEquipment()
{
    if (!offer_ || offer_->cards[0].gift != Gift::Gear) return false;
    offer_.reset();
    fight_.record.treasure += 8;
    if (notice() != Notice::ShrineFound) notify(Notice::Bank);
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
    if (choice.gift == Gift::Temper) notify(Notice::Tempered);
    if (choice.gift == Gift::Form)
    {
        ++finds.forms;
        if (Form(choice.ranks) == Form::Hidden) ++finds.hiddenForms;
        notify(Notice::Path);
    }
    if (choice.gift == Gift::Trait) notify(Notice::Trait);
    if (f.build.evolvedCount() > f.record.evolved) notify(Notice::Mastery);
    f.record.evolved = f.build.evolvedCount();
    finds.elements = f.build.evolved(Art::Frost) && f.build.evolved(Art::Flames);
    f.record.relics = f.build.relicCount();
    f.player.unit->invincible = std::max(f.player.unit->invincible, ticks(.42f));
    if (choice.gift == Gift::Technique)
    {
        const Art art = Art(choice.key);
        if (f.build.rank(art) >= FormRank && f.build.form(art) == Form::None)
        {
            const auto stage = secretFor(art);
            offer_ = f.build.formChoice(art, f.expedition.legacy.knows(stage) || (finds.shrine && stage == f.expedition.stage));
            return;
        }
    }
    decide();
}

void Game::retreat()
{
    outcome_ = Outcome::Retreat;
}

void Game::move(Input input)
{
    auto& f = fight_;
    auto& p = f.player;
    p.previous = p.position;
    p.previousStride = p.stride;
    p.landed = false;
    if (p.unit->controlled()) return;
    if (p.dashDelay) --p.dashDelay;
    const bool moving = lengthSquared(input.move) > .001f;
    if (moving && !p.dash)
    {
        p.heading = direction(input.move);
        if (f.frame - p.lastCast > 18) p.facing = p.heading;
    }
    if (input.dash && !p.dashDelay) f.dash();
    if (!moving && !p.dash)
    {
        p.previousStride = p.stride = 0;
        return;
    }
    const Pointf velocity = p.heading * ((p.dash ? 752.f : moveSpeed(f, *p.unit, f.build.stats().speed)) / TickRate);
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
    if (std::abs(player.x + offset.x) > World::Extent - 36) offset.x *= -1;
    if (std::abs(player.y + offset.y) > World::Extent - 36) offset.y *= -1;
    return player + offset;
}

void Game::spawn(Kind kind, Pointf position)
{
    auto& f = fight_;
    // A keeper, three duelists, all timed champions and the final boss can coexist.
    constexpr int reserve = 1 + 3 + (Stages.back().seconds-30)/ChampionInterval + 1;
    const bool special = kind == Kind::Boss || kind == Kind::Keeper || kind == Kind::Champion || kind == Kind::Duelist;
    if (!special && f.crowd.enemies.size() >= Crowd::Capacity-reserve) return;
    assert(f.crowd.enemies.size() < Crowd::Capacity);
    const auto& tier = Tiers[id(f.expedition.tier)];
    const auto& type = Types[id(kind)];
    const int stage = id(f.expedition.stage);
    const float progress = std::min(1.f, float(f.frame) / ticks(float(bossTime())));
    const bool boss = kind == Kind::Boss;
    const float strength = tier.health * (1.f + stage * .055f);
    const float base = 16.f + progress * 40.f + progress * progress * (56.f + 32 * id(f.expedition.tier));
    const float health = boss ? 8200.f + stage * 780.f :
        kind == Kind::Champion ? 435.f + 3620.f*progress*progress + 975.f*progress : base * type.health;
    const int hp = int(strength * health);
    const float pace = (77 + progress * 52.f + stage * 3) * tier.speed * type.speed;
    const int power = std::max(1, int((type.power + stage + progress * 6) * tier.damage));
    const int serial = ++nextSerial_;
    if (nextHead_ == int(heads_.size())) shuffleHeads();
    const int style = kind == Kind::Champion ? championStyle(f.record.seconds) : 0;
    const int head = boss ? Stages[stage].bossHead :
        kind == Kind::Champion ? Champions[style].head : heads_[nextHead_++];
    if (boss) bossSerial_ = serial;
    f.world.resolve(position, type.size, {});
    f.spawn({.position = position, .serial = serial, .head = head, .kind = kind,
        .radius = type.size, .speed = pace, .power = power,
        .cooldown = kind == Kind::Champion ? 48 : 45 + serial % 75, .style = style}, hp);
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
    nextIntercept_ += ticks(abyss ? 13.f : 23.f);
}

void Game::battleEvents()
{
    auto& f = fight_;
    const auto stage = f.expedition.stage;
    const int tier = id(f.expedition.tier);
    const float progress = std::min(1.f, float(f.frame) / ticks(float(bossTime())));
    auto roll = [&](int n) { return f.random.nextInt(ChessRngStream::EnemyLineup, n); };
    auto angle = [&] { return roll(65536) * (Tau / 65536); };
    if (f.frame == ticks(float(bossTime())))
    {
        spawn(Kind::Boss, spawnPoint(angle(), 430));
        notify(Notice::Boss);
    }
    if (nextEncounter() < bossTime() && f.frame == ticks(float(nextChampion_)))
    {
        spawn(Kind::Champion, spawnPoint(angle(), 416));
        nextChampion_ += ChampionInterval;
        notify(Notice::Champion);
    }
    if (f.frame == nextElite_ && !bossSerial_)
    {
        nextElite_ += ticks(34.f - 4 * tier);
        spawn(Kind::Elite, spawnPoint(angle(), 680));
        notify(Notice::Elite);
    }
    if (tier >= id(Tier::Veteran) && f.frame == nextIntercept_ && !bossSerial_) intercept();
    if (f.frame == nextBand_)
    {
        // Echoes arrive shoulder-to-shoulder in a wedge. The second flank closes behind the player.
        // Vary the depth instead of stacking a whole group at one point.
        const float density = Tiers[tier].density;
        nextBand_ += ticks((5.4f - progress * 2.6f) / std::sqrt(density));
        const int rows = 3 + int(progress * 3);
        const int half = 3 + int(2.5f * progress) + tier / 2;
        const int flanks = !bossSerial_ && (progress > .33f || trial_.remaining) ? 2 : 1;
        const float entry = roll(3) ? angle() : float(f.player.heading.getAngle()) + (roll(128) - 64) * .01f;
        for (int side = 0; side < flanks; ++side)
        {
            const float bearing = entry + side * (Tau * .5f + .35f);
            const float distance = 525.f + std::abs(std::cos(bearing)) * 182.f;
            for (int row = 0; row < rows; ++row)
                for (int col = -half; col <= half; ++col)
                {
                    const float theta = bearing + (col + .5f * (row % 2)) * .061f;
                    spawn(Kind::Echo, spawnPoint(theta, distance + row * 32 + std::abs(col) * 15));
                }
        }
    }
    if (f.frame % ticks(30) == 0 && !bossSerial_)
    {
        ambushUntil_ = f.frame + ticks(6);
        if (notice() != Notice::Champion) notify(Notice::Ambush);
        const int count = 14 + wave() * 4 + tier * 5;
        const float offset = angle();
        for (int i = 0; i < count; ++i)
        {
            spawn(stage == Stage::Summit ? Kind::Rider : Kind::Runner, spawnPoint(offset + Tau * i / count, 790));
            for (int row = 0; row < 3; ++row)
                spawn(Kind::Echo, spawnPoint(offset + Tau * (i + .5f * (row % 2)) / count, 584.f + 46 * row));
        }
    }
    if (f.frame == nextHazard_)
    {
        nextHazard_ += ticks(stage == Stage::Sanctum ? 5.f : 10.f);
        const int number = stage == Stage::Snow || stage == Stage::Sanctum ? 4 : 2;
        for (int i = 0; i < number; ++i)
        {
            if (stage == Stage::Peach)
            {
                const auto inward = polar(angle());
                f.shoot(f.player.position - inward * 450, inward * 225, int(14 * Tiers[tier].damage));
            }
            else
                f.hazard(f.player.position + polar(angle()) * (i * 70), 84.f + id(stage) * 5, 68 + i * 12,
                    int((15 + id(stage)) * Tiers[tier].damage), stage == Stage::Bamboo ? BattleStatusKind::Poison :
                    stage == Stage::Snow ? BattleStatusKind::Bleed : BattleStatusKind::Count);
        }
    }
    const float surge = f.frame < ambushUntil_ || trial_.remaining ? 1.8f : 1.f;
    const float pressure = bossSerial_ ? .7f : 1.f;
    const float perSecond = (3.8f + 13 * progress + 10 * progress * progress) * Tiers[tier].density;
    spawnCredit_ += perSecond * pressure * surge / TickRate;
    while (spawnCredit_ >= 1)
    {
        --spawnCredit_;
        const int pattern = roll(100);
        Kind kind = Kind::Foot;
        if (pattern < 12 + (stage == Stage::Snow ? 13 : 0)) kind = Kind::Runner;
        else if (pattern >= 86 && f.frame > ticks(20)) kind = Kind::Guard;
        else if (pattern >= 76 && (stage == Stage::Peach || stage == Stage::Palace || progress > .4f))
            kind = Kind::Archer;
        else if (pattern >= 67 && (stage == Stage::Summit || stage == Stage::Palace || progress > .55f))
            kind = Kind::Rider;
        else if (stage == Stage::Sanctum && pattern >= 60) kind = Kind::Guard;
        spawn(kind, spawnPoint(angle(), 830.f + roll(160)));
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
                spawn(Kind::Rider, spawnPoint(float(aim.getAngle()) + side * (1.2f + .16f * i), 480));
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
        const int shots = 10 + stage * 2;
        for (int i = 0; i < shots; ++i)
            f.shoot(boss.position, polar(Tau * i / shots + bossPattern_ * .31f) * 194, boss.power);
    }
    else
    {
        boss.windUp(aim, 48);
    }
    if (enraged || stage == id(Stage::Palace))
        for (int i : {-1, 0, 1})
        {
            auto direction = aim;
            f.shoot(boss.position, direction.rotate(i * .24f) * 226, boss.power);
        }
    boss.cooldown = (enraged ? 96 : 128) - id(f.expedition.tier) * 8;
}

void Game::championAttack(Enemy& e, Pointf aim)
{
    auto& f = fight_;
    const bool furious = e.unit->vitals.hp * 2 < e.unit->vitals.maxHp;
    const float angle = e.pattern++ * .62f;
    const auto center = f.player.position;
    if (e.style == 0)
    {
        // Parallel slashes leave the center free just long enough for a delayed lunge.
        for (int side : {-1,1})
            for (int i = -1; i <= (furious ? 2 : 1); ++i)
                f.hazard(center + perpendicular(aim)*(side*126) + aim*(i*94), 53, 46+i*6, e.power);
        e.windUp(aim, furious ? 32 : 43);
    }
    else if (e.style == 1)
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
    e.cooldown = (furious ? 128 : 159) - 8*id(f.expedition.tier);
}

void Game::advanceCrowd()
{
    auto& f = fight_;
    const auto player = f.player.position;
    f.world.routeTo(player);
    f.crowd.index(player);
    auto& enemies = f.crowd.enemies;
    // A boss may summon riders. Combat reserves the entire bounded crowd, and reinforcements
    // enter the spatial index after their summoner has finished moving.
    const int present = int(enemies.size());
    for (int i = 0; i < present; ++i)
    {
        auto& e = enemies[i];
        if (e.unit->vitals.hp <= 0) continue;
        e.previous = e.position;
        e.previousStride = e.stride;
        if (e.flash) --e.flash;
        if (e.unit->controlled()) continue;
        if (e.cooldown) --e.cooldown;
        const auto offset = player - e.position;
        const float d2 = lengthSquared(offset);
        if (d2 > 1310 * 1310)
        {
            // Return stragglers beyond the visible area. Elites keep their damage and identity.
            e.previous = e.position = spawnPoint(f.random.nextInt(ChessRngStream::EnemyLineup, 4096) * (Tau / 4096), 870);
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
        else if (e.kind == Kind::Champion)
        {
            if (!e.cooldown && d2 < 585*585) championAttack(e, aim);
            if (e.style && d2 < 210*210) speed *= .52f;
        }
        else if (e.kind == Kind::Archer || e.kind == Kind::Elite || e.kind == Kind::Keeper)
        {
            if (d2 < 480 * 480 && !e.cooldown)
            {
                e.windUp(aim, 30);
                e.cooldown = e.kind == Kind::Keeper ? 108 : 170 + e.serial % 65;
            }
            if (e.kind == Kind::Archer && d2 < 310 * 310) speed *= .2f;
        }
        else if (e.charges() && d2 < 385 * 385 && !e.cooldown)
        {
            e.windUp(aim, 34);
            e.cooldown = e.kind == Kind::Duelist ? 126 : 185;
        }

        auto delta = f.world.pursuit(e.position, player) * (speed / TickRate);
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
                        f.shoot(e.position, e.shotDirection(shot) * 216, e.power);
                }
            }
        }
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
        if (lengthSquared(e.position - player) < reach * reach && f.wound(e.power, Counter::Edge))
            e.momentum = -aim * 9;
    }
    f.crowd.index(player);
}

void Game::fatalities()
{
    auto& f = fight_;
    auto& enemies = f.crowd.enemies;
    explosions_.clear();
    int waves{};
    for (const auto& e : enemies)
    {
        if (e.unit->vitals.hp > 0) continue;
        ++f.record.kills;
        f.knockAway(e);
        if (e.kind != Kind::Echo || e.serial % 4 == 0)
            f.drop(e.position, Loot::Jade, e.strong() ? 16 : e.kind == Kind::Guard ? 3 : 1);
        if (e.kind == Kind::Boss)
        {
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
        if (e.strong() && f.build.has(Trait::Duelist)) f.restore(12);
        if (e.diedPoisoned && f.build.pieces(Suit::Venom) == 3) f.spill(e.position, Art::Venom);
        if (e.chilled() && f.build.has(Relic::IceWine)) f.spill(e.position, Art::Flames);
        if (f.build.has(Relic::Signet) && f.record.kills % 40 == 0) ++waves;
        if (f.build.has(Relic::Blade) && f.record.kills % 20 == 0) f.restore(3);
        if (f.build.has(Relic::Fire) && f.record.kills % 5 == 0) explosions_.push_back(e.position);
        if (e.kind == Kind::Echo || e.kind == Kind::Champion || e.kind == Kind::Duelist) continue;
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
    if (waves || !explosions_.empty())
    {
        f.crowd.index(f.player.position);
        for (int i = 0; i < waves; ++i) f.shockwave();
        for (auto center : explosions_) f.explode(center);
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
    if (fight_.expedition.stage == Stage::Sanctum) legendProgress_ = 0;
    if (source == Source::Sword)
    {
        trial_.remaining = ticks(22);
        for (int i = 0; i < 3; ++i) spawn(Kind::Duelist, spawnPoint(i*Tau/3, 255));
    }
    else if (source == Source::Bell)
    {
        trial_.remaining = ticks(13);
        const float angle = float(fight_.player.heading.getAngle());
        for (int i = 0; i < 3; ++i)
            trial_.seals[i] = spawnPoint(angle + i*Tau/3, 212);
    }
    for (int i = 0; i < 8; ++i) spawn(Kind::Runner, spawnPoint(i*Tau/8, 480));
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
        if (f.expedition.stage == Stage::Sanctum && f.player.unit->vitals.hp*2 < f.build.stats().life) ++legendProgress_;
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
        if (trial_.source == Source::Bell)
        {
            finds.wonBell = true;
            discover(Artifact::Compass);
        }
        ++pendingChests_;
        absorb();
    }
    else if (!trial_.remaining)
    {
        if (trial_.source == Source::Sword)
            std::erase_if(fight_.crowd.enemies, [](const Enemy& e) { return e.kind == Kind::Duelist; });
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
    if (noticeTime_) --noticeTime_;
    f.record.seconds = f.frame / TickRate;
    const bool revived = f.player.revived;
    f.beginStep();
    if (f.player.unit->alive)
    {
        move(input);
        // Only a move already held when the button was pressed can be released.
        if (input.counter && !f.player.unit->controlled()) f.returnMove();
        battleEvents();
        advanceCrowd();
        if (f.player.unit->alive) f.advance();
    }
    if (!revived && f.player.revived)
    {
        f.record.finds.revived = true;
        notify(Notice::Revived);
    }
    if (f.player.unit->vitals.hp <= 0)
    {
        outcome_ = Outcome::Defeat;
        return;
    }
    f.record.untouched = std::max(f.record.untouched, (f.frame - f.player.lastWound) / TickRate);
    if (f.frame % ticks(5) == 0) f.restore(f.build.stats().regeneration);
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
