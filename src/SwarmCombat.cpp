#include "SwarmCombat.h"
#include "battle/BattleMath.h"
#include "battle/BattleMovementPhysics.h"
#include "battle/BattleWaveGeometry.h"

#include <cassert>
#include <cmath>
#include <numbers>
#include <span>
#include <utility>

namespace KysChess::Swarm
{
namespace
{
constexpr float Tau = 2 * std::numbers::pi_v<float>;
constexpr int MissileLimit = 640;
constexpr int FieldLimit = 160;
constexpr int HazardLimit = 64;
constexpr int LootLimit = 640;
constexpr int EffectLimit = 360;
constexpr int ReturnFrame = ticks(.78f);
}

void Crowd::index(Pointf center)
{
    origin_ = center - Pointf{Side * Cell * .5f, Side * Cell * .5f};
    buckets_.fill(-1);
    assert(enemies.size() <= Capacity);
    for (int i = 0; i < int(enemies.size()); ++i)
    {
        const auto& enemy = enemies[i];
        assert(enemy.radius <= MaxRadius);
        auto& bucket = buckets_[row(enemy.position.y) * Side + column(enemy.position.x)];
        next_[i] = bucket;
        bucket = i;
    }
}

Pointf Crowd::separation(int index) const
{
    const auto& self = enemies[index];
    const auto position = self.position;
    const int cx = column(position.x);
    const int cy = row(position.y);
    Pointf force;
    int count{};
    for (int y = std::max(0, cy - 1); y <= std::min(Side - 1, cy + 1); ++y)
        for (int x = std::max(0, cx - 1); x <= std::min(Side - 1, cx + 1); ++x)
            for (int i = buckets_[y * Side + x]; i != -1; i = next_[i])
            {
                if (index == i) continue;
                const auto& other = enemies[i];
                const auto delta = position - other.position;
                const float reach = std::min(float(Cell), self.radius + other.radius + 4);
                const float d2 = lengthSquared(delta);
                if (d2 >= reach * reach) continue;
                if (d2 > .001f) force += delta * ((reach / std::sqrt(d2) - 1) * .24f);
                else force.x += i < index ? 1.f : -1.f;
                // The inner ring can be extremely dense. A bounded neighborhood avoids a quadratic pile-up.
                if (++count == 12) return force;
            }
    return force;
}

Enemy* Crowd::nearest(Pointf position, float range, bool preferStrong)
{
    float best = range * range;
    Enemy* target{};
    for (auto& enemy : enemies)
    {
        if (enemy.hp <= 0) continue;
        float d2 = lengthSquared(position - enemy.position);
        if (d2 > range * range) continue;
        if (preferStrong && enemy.strong()) d2 -= range * range;
        if (d2 < best)
        {
            target = &enemy;
            best = d2;
        }
    }
    return target;
}

Combat::Combat(Expedition start, const Table<Perk, int>& perks, const Battle::BattleAttackTagConfig& tags) :
    expedition(start), random(start.seed), build(start.hero, perks, start.page, start.legacy), world(start), tags_(tags)
{
    player.hp = build.stats().life;
    record.level = player.level;
    record.finds.largestSet = build.largestSet();
    crowd.enemies.reserve(Crowd::Capacity);
    missiles.reserve(MissileLimit);
    fields.reserve(FieldLimit + HazardLimit);
    effects.reserve(EffectLimit);
    bodies.reserve(BodyLimit);
    loot.reserve(LootLimit);
}

void Combat::show(Visual kind, Pointf from, Art art, float radius, int duration, Pointf to, int value, bool critical)
{
    if (effects.size() >= EffectLimit) return;
    effects.push_back({kind, from, to, art, radius, duration, duration, value, critical});
}

void Combat::playerCue(BattleCommonVfx cue, Art art, float radius, int duration)
{
    if (effects.size() >= EffectLimit) return;
    effects.push_back({.kind = Visual::PlayerCue, .art = art, .radius = radius,
        .duration = duration, .life = duration, .cue = cue});
}

void Combat::restore(int amount)
{
    player.hp = std::min(player.hp + amount, build.stats().life);
}

void Combat::deflect(Pointf center, float radius)
{
    // The incoming missile may itself trigger this counter. Retire it during
    // the normal compaction pass without invalidating the current iteration.
    for (auto& shot : missiles)
        if (shot.art == Art::Count && lengthSquared(shot.position-center) <= radius*radius)
        {
            shot.life = 0;
            deflected_ = true;
        }
}

void Combat::freeze(Pointf center, float radius, int duration, int damage)
{
    crowd.within(center, radius, [duration](Enemy& e) {
        if (!e.strong()) e.frozen = std::max(e.frozen, duration);
    });
    if (damage) pulse(center, radius, Art::Frost, damage, 2, true);
    else show(Visual::Flash, center, Art::Frost, radius, 24);
}

bool Combat::wound(int damage, Counter source)
{
    if (player.hp <= 0) return false;
    if (player.immunity)
    {
        // The grace period after landing and all other immunity grant no move.
        if ((player.dash || player.landed) && !player.borrowedThisDash && player.held == Counter::Count)
        {
            player.held = source;
            player.borrowedPower = damage;
            player.borrowedThisDash = true;
            playerCue(BattleCommonVfx::StatusMana, Art::Meridians, 80, 16);
        }
        return false;
    }
    player.lastWound = frame;
    player.immunity = build.has(Relic::Robe) ? ticks(.95f) : ticks(.64f);
    player.hp -= std::max(1, int(std::round(damage * (1 - build.stats().protection))));
    if (build.has(Relic::Pill) && frame >= nextPill_ && player.hp > 0 && player.hp*10 < build.stats().life*3)
    {
        restore(35);
        nextPill_ = frame + ticks(25);
        playerCue(BattleCommonVfx::CueHeal, Art::Stars, 110, 28);
    }
    if (player.hp <= 0 && !player.revived && build.has(Relic::Snow))
    {
        player.revived = true;
        player.hp = build.stats().life / 2;
        player.immunity = ticks(3);
        playerCue(BattleCommonVfx::CueHeal, Art::Frost, 200, 45);
    }
    if (build.has(Relic::Thorn))
        pulse(player.position, 156, Art::Count, 100, 14.f);
    if (build.has(Trait::Resolve))
    {
        player.dashDelay = 0;
        deflect(player.position, 186);
        show(Visual::Flash, player.position, Art::Meridians, 186, 16);
    }
    if (const int power = build.value(Gear::Seal))
    {
        const bool full = build.pieces(Suit::Iron) == 3;
        pulse(player.position, 175, Art::Flames, power*(full ? 2 : 1), 8.f, true);
        if (full) ground(player.position, 144, Art::Flames, power/3, ticks(2), true);
    }
    if (const int duration = build.value(Gear::Fur)) freeze(player.position, 181, duration);
    if (expedition.page == Stage::Snow)
    {
        freeze(player.position, 218, ticks(1));
        deflect(player.position, 218);
    }
    return true;
}

void Combat::dash()
{
    player.dash = ticks(.23f);
    player.borrowedThisDash = false;
    player.immunity = std::max(player.immunity, ticks(.38f));
    player.dashDelay = build.stats().dashDelay;
    if (build.has(Relic::Gourd)) ground(player.position, 125, Art::Venom, 24, ticks(5), true);
}

void Combat::returnMove()
{
    if (player.held == Counter::Count || wave) return;
    const auto move = std::exchange(player.held, Counter::Count);
    const bool slash = move == Counter::Edge;
    const float range = float(slash
        ? 300 + Battle::battleAttackExtraTravelUnits(tags_, Battle::BattleAttackForm::Fan, true)
        : move == Counter::Mirror ? tags_.ring.ultimateRadiusUnits : tags_.ring.normalRadiusUnits);
    auto forward = player.heading;
    if (slash)
    {
        auto* target = crowd.nearest(player.position, range, true);
        if (target && lengthSquared(target->position - player.position) > .001f)
            forward = direction(target->position - player.position);
        player.facing = forward;
    }
    const int power = 24 + 3 * (player.level + player.borrowedPower);
    wave = ReturnWave{move, player.position, forward, range, tags_.fan.slope,
        slash ? power * 2 : power, ticks(move == Counter::Mirror ? .58f : .4f)};
    ++returns;
}

void Combat::advanceWave()
{
    if (!wave) return;
    auto& w = *wave;
    if (w.age == w.duration)
    {
        wave.reset();
        return;
    }
    ++w.age;
    const int damage = int(Battle::battleTravelStrength(w.power, tags_.travelDecayPct(w.form()), w.age, w.duration));
    const float inner = w.radius({0}), outer = w.radius();
    crowd.within(w.origin, outer, [&](Enemy& enemy) {
        if (enemy.lastCounter == returns || !Battle::battleWaveContacts(w.form(), w.origin, w.forward,
            inner, outer, enemy.radius, enemy.position, w.slope)) return;
        enemy.lastCounter = returns;
        const bool quake = w.move == Counter::Quake;
        strike(enemy, Art::Count, damage, quake ? 13.f : 4.f, enemy.position - w.origin);
        if (quake && !enemy.strong()) enemy.frozen = std::max(enemy.frozen, ticks(.8f));
    });
}

bool Combat::reflect(Missile& shot)
{
    if (!wave || wave->move != Counter::Mirror) return false;
    const auto contact = Battle::battleRingIntercept(wave->origin, wave->radius({0}), wave->radius(),
        shot.previous, shot.position);
    if (!contact) return false;
    // Convert in place, even at the missile cap. The reflected head starts on the painted crest.
    const int damage = shot.damage * 3 + wave->power / 2;
    shot = {*contact, -direction(shot.velocity) * 10.f, Art::Meridians, damage, 15, ticks(1.2f), 3, false, false, true};
    show(Visual::Impact, *contact, Art::Meridians, 34, 12);
    return true;
}

void Combat::knockAway(const Enemy& enemy)
{
    // Keep landing poses out of the active crowd and the short-lived impact effect budget.
    const auto force = Battle::deathKickVelocity(enemy.impact, enemy.finalDamage);
    const Fallen body{enemy.position, force, enemy.head, enemy.kind, force.x > 0,
        Battle::DeathKickImpactHeight, ++bodySequence_};
    if (bodies.size() < BodyLimit) bodies.push_back(body);
    else *std::ranges::min_element(bodies, {}, &Fallen::sequence) = body;
}

void Combat::advanceBodies()
{
    // Integrate the battle kick at 60 Hz. Render height is separate from ground collision.
    constexpr float step = .31f;
    constexpr float gravity = Battle::BattleMovementConfig{}.gravity;
    for (auto& body : bodies)
    {
        body.previous = body.position;
        body.previousHeight = body.height;
        if (body.grounded) ++body.grounded;
        else
        {
            body.height += body.velocity.z * step;
            body.velocity.z += gravity * step;
            if (body.height <= 0)
            {
                body.height = 0;
                body.grounded = 1;
                body.velocity.z = 0;
            }
        }
        if (body.grounded > 13) continue;
        const auto delta = Pointf{body.velocity.x,body.velocity.y} * step;
        const auto intended = body.position + delta;
        body.position = intended;
        world.resolve(body.position, 6, delta);
        if (lengthSquared(body.position-intended) > .01f)
            body.velocity.x = body.velocity.y = 0;
        if (body.grounded) body.velocity *= .66f;
    }
    std::erase_if(bodies, [](const Fallen& body) { return body.grounded >= Fallen::Rest+Fallen::Fade; });
}

void Combat::strike(Enemy& enemy, Art art, int damage, float push, Pointf incoming)
{
    if (enemy.guard) return;
    const auto& stats = build.stats();
    const bool hurt = player.hp * 2 < stats.life;
    const bool fury = hurt && build.has(Trait::Fury);
    const bool critical = random.nextInt(ChessRngStream::BattleSeed, 100) < stats.critical + 40*fury;
    float boost = build.has(Relic::Wine) && hurt ? 1.65f : 1.f;
    if (build.has(Trait::Still) && still_ >= TickRate) boost *= 1.42f;
    if (build.has(Trait::Ambush) && enemy.hp == enemy.maxHp) boost *= 1.75f;
    if (enemy.slowed || enemy.frozen)
    {
        boost *= 1.f + .01f*build.value(Gear::Moon);
        if (art == Art::Frost && build.form(art) == Form::Second) boost *= 2;
    }
    if (enemy.strong())
    {
        boost *= 1.f + .6f*build.has(Relic::Drum) + .15f*(expedition.page == Stage::Summit)
            + .01f*build.value(Gear::Pestle) + .45f*build.has(Trait::Duelist);
        if (art == Art::Dragon && build.form(art) == Form::First) boost *= 1.5f;
        if (art == Art::Thunder && build.form(art) == Form::Second) boost *= 2;
    }
    damage = std::max(1, int(damage * boost * stats.power * (critical ? 2 + int(fury) : 1)));
    // Each broken seal gives the boss time to unleash another attack pattern.
    if (enemy.kind == Kind::Boss && enemy.phase < 2)
    {
        const int seal = enemy.maxHp * (2 - enemy.phase) / 3;
        if (enemy.hp - damage <= seal)
        {
            damage = enemy.hp - seal;
            ++enemy.phase;
            enemy.guard = ticks(2.8f);
            enemy.cooldown = 1;
            show(Visual::Flash, enemy.position, Art::Count, 180, 36);
        }
    }
    const int committed = std::min(damage, enemy.hp);
    if (art != Art::Count) player.damage[id(art)] += committed;
    enemy.hp -= damage;
    const auto impact = lengthSquared(incoming) > .001f ? incoming : enemy.position - player.position;
    if (enemy.hp <= 0)
    {
        enemy.finalDamage = committed;
        enemy.impact = impact;
    }
    enemy.flash = 7;
    if (critical && (build.has(Relic::Needle) || build.pieces(Suit::Snow) >= 2))
        enemy.slowed = std::max(enemy.slowed, ticks(1.5f));
    if (critical && art != Art::Count && !enemy.poison && build.value(Gear::Snake))
    {
        enemy.poison = ticks(3);
        enemy.poisonDamage = build.value(Gear::Snake);
    }
    if (art == Art::Staff && build.form(art) == Form::Second && !enemy.strong())
        enemy.frozen = std::max(enemy.frozen, ticks(.5f));
    if (art == Art::Frost && enemy.kind != Kind::Boss)
    {
        enemy.slowed = std::max(enemy.slowed, ticks(1.6f));
        if (build.evolved(art) && !enemy.strong()) enemy.frozen = std::max(enemy.frozen, ticks(.72f));
    }
    if (push && !enemy.charging)
        enemy.momentum += direction(impact) * (push * (enemy.strong() ? .15f : 1.f));
    if (numberDelay_ == 0 || (enemy.strong() && critical))
    {
        show(Visual::Number, enemy.position, art, 0, 31, {}, damage, critical);
        numberDelay_ = 4;
    }
}

int Combat::pulse(Pointf center, float radius, Art art, int damage, float push, bool relic)
{
    int hit{};
    crowd.within(center, radius, [&](Enemy& enemy) {
        strike(enemy, relic ? Art::Count : art, damage, push, enemy.position-center);
        ++hit;
    });
    show(Visual::Ring, center, art, radius, 19);
    return hit;
}

void Combat::explode(Pointf center)
{
    pulse(center, 91, Art::Flames, 45, 2.f, true);
}

void Combat::spill(Pointf center, Art art)
{
    ground(center, 88, art, 12, ticks(1.6f), true);
}

void Combat::shockwave()
{
    deflect(player.position, 230);
    pulse(player.position, 230, Art::Thunder, 40 + player.level, 15, true);
    if (deflected_) retireMissiles();
}

void Combat::drop(Pointf position, Loot kind, int value)
{
    // A defeated formation should leave a few valuable gems, not a wall of overlapping glints.
    // Only merge nearby, loose jade. Moving drops and all interactive items keep their positions.
    if (kind == Loot::Jade && loot.size() >= 128)
    {
        const auto recent = std::span(loot).last(64);
        for (auto& other : recent)
        {
            if (other.kind != kind || other.pulled || other.value + value > 12) continue;
            if (lengthSquared(other.position - position) > 38 * 38) continue;
            other.previous = other.position = position;
            other.value += value;
            return;
        }
    }
    if (loot.size() == LootLimit)
    {
        // Compact in batches, oldest first. The newest kill still drops its jade where it fell.
        // Keep attracted loot on its way to the hero, including during a magnet sweep.
        std::array<Pickup*, id(Loot::Chest) + 1> pending{};
        const bool mostlyItems = std::ranges::count(loot, Loot::Jade, &Pickup::kind) < LootLimit / 4;
        int merged{};
        for (auto& drop : loot)
        {
            if (drop.kind != Loot::Jade && !mostlyItems) continue;
            auto& previous = pending[id(drop.kind)];
            if (previous)
            {
                drop.value += std::exchange(previous->value, 0);
                drop.pulled |= previous->pulled;
                previous = nullptr;
                if (++merged == LootLimit / 3) break;
            }
            else previous = &drop;
        }
        assert(merged > 0);
        std::erase_if(loot, [](const Pickup& p) { return !p.value; });
    }
    loot.push_back({position, kind, value});
}

void Combat::launch(Pointf from, Pointf aim, Art art, int damage, int pierce, float speed,
    float radius, bool returning, bool split, bool secondary)
{
    if (missiles.size() >= MissileLimit) return;
    if (expedition.page == Stage::Summit) pierce += 3;
    pierce += build.value(Gear::Rainbow);
    missiles.push_back({from, aim * (speed / TickRate), art, damage, radius,
        returning ? ReturnFrame * 2 : ticks(1.34f), std::min(pierce, 16), returning, split, secondary});
}

void Combat::shoot(Pointf from, Pointf velocity, int power)
{
    if (missiles.size() < MissileLimit)
        missiles.push_back({from, velocity * (1.f / TickRate), Art::Count, power, 8, ticks(4), 1});
}

void Combat::hazard(Pointf position, float radius, int delay, int power)
{
    // A screen full of burning daggers must leave space for every enemy warning.
    if (fields.size() < FieldLimit + HazardLimit)
        fields.push_back({position, radius, delay, delay, Art::Count, power, true});
}

void Combat::ground(Pointf position, float radius, Art art, int damage, int duration, bool relic, bool follows)
{
    if (fields.size() < FieldLimit)
        fields.push_back({position, radius, duration, duration, art, damage, false, relic, follows});
}

int Combat::bellCount() const
{
    const int rank = build.rank(Art::Bell);
    if (!rank) return 0;
    return 2 + (rank + 1) / 2 + build.stats().bonus + 2*(build.form(Art::Bell) == Form::Second);
}

Pointf Combat::bellPosition(int i, FrameSample sample) const
{
    const int n = bellCount();
    const bool outer = i >= n;
    const float angle = (outer ? -1.f : 1.f) * sample.tick(frame) * .064f + float(i % n) * Tau / n;
    const auto form = build.form(Art::Bell);
    const float scale = form == Form::First ? .72f : form == Form::Second ? 1.34f : 1.f;
    return sample.position(player) + polar(angle) * ((outer ? 142.f : 85.f) * build.stats().size * scale);
}

float Combat::castRange(Art art) const
{
    // A short-range art must be able to reach its target before spending its full cooldown.
    const int rank = build.rank(art);
    const float size = build.stats().size;
    switch (art)
    {
    case Art::Blade: return (130.f + 9 * rank) * size * (build.form(art) == Form::First ? 1.3f : 1.f);
    case Art::Stars: return (180.f + 13 * rank) * size;
    case Art::Frost: return (200.f + 13 * rank) * size * (build.evolved(art) ? 1.45f : 1.f)
        * (build.form(art) == Form::First ? .9f : 1.f);
    case Art::Bell: return 260.f * size;
    default: return 475.f;
    }
}

void Combat::cast(Art art, Enemy& target, float range)
{
    const auto& stats = build.stats();
    const int rank = build.rank(art);
    const int extra = stats.bonus;
    const int count = (rank - 1) / 2 + extra;
    const bool ultimate = build.evolved(art);
    const auto form = build.form(art);
    const bool first = form == Form::First, second = form == Form::Second, hidden = form == Form::Hidden;
    const int damage = build.damage(art, rank);
    const Pointf from = player.position;
    Pointf aim = direction(target.position - from);
    if (!aim.x && !aim.y) aim = player.heading;
    if (art != Art::Bell)
    {
        player.facing = aim;
        player.lastCast = frame;
        player.casting = art;
    }
    const auto fan = [&](int amount, float spread, int pierce, float speed, float radius) {
        for (int i = 0; i < amount; ++i)
        {
            const float offset = (i - (amount - 1) * .5f) * spread;
            auto shot = aim;
            shot.rotate(offset);
            launch(from, shot, art, damage, pierce, speed, radius * stats.size,
                (art == Art::Swords && ultimate) || (art == Art::Meridians && hidden), art == Art::Meridians && ultimate);
        }
    };

    switch (art)
    {
    case Art::Fist:
        fan(1 + count, .23f, 3 + rank + 4*first, 535, second ? 46.5f : 31.f);
        break;
    case Art::Swords:
        fan(2 + count + 2*first, first ? .078f : .115f, 6 + rank, 740, 18);
        if (second)
        {
            aim = -aim;
            fan(3, .22f, 6+rank, 740, 18);
        }
        if (hidden) burst(art, 8, damage, false);
        break;
    case Art::Blade:
        pulse(from, range, art, damage, first ? 10.f : 5.f);
        if (second) ground(from, range, art, damage*3/5, 14);
        if (hidden) ground(target.position, range, art, damage, 7);
        if (ultimate) ground(from, range, art, damage, 9);
        break;
    case Art::Venom:
    {
        const float radius = (96.f + rank * 8) * stats.size * (first ? 1.4f : 1.f);
        ground(second ? from : target.position, radius, art, damage * (ultimate ? 2 : 1),
            ticks(first ? 1.9f : 2.9f), false, second);
        if (hidden)
            for (int side : {-1,1})
                ground(target.position + perpendicular(aim)*(radius*side), radius, art, damage, ticks(2));
        if (ultimate) ground(from, radius, art, damage * 2, ticks(2), false, true);
        break;
    }
    case Art::Meridians:
        fan(3 + count + 3*second, first ? .067f : .24f, 3 + rank + 4*first, 680, 18);
        break;
    case Art::Bell:
        for (int i = 0; i < bellCount() * (ultimate ? 2 : 1); ++i)
            crowd.within(bellPosition(i), 32 * stats.size, [&](Enemy& e) { strike(e, art, damage, 1.2f); });
        break;
    case Art::Frost:
        pulse(from, range, art, damage, 2.8f);
        if (hidden) ground(from + aim*range, range*.76f, art, damage, 23);
        break;
    case Art::Dragon:
        fan((ultimate ? 2 : 1) + count, .18f, 14, 470, second ? 73.6f : 46.f);
        if (hidden)
            for (int side : {-1,1}) launch(from+perpendicular(aim)*(side*84.f), aim, art, damage, 14, 470, 46*stats.size);
        break;
    case Art::Stars:
    {
        const int hits = pulse(from, range, art, damage, second ? 7.f : -5.f);
        restore(std::min(first ? 9 : 4, hits));
        if (hidden) deflect(from, range);
        if (ultimate) ground(from, range, art, damage, 18);
        break;
    }
    case Art::Flames:
    {
        const int shots = 6 + rank + 2 * extra + 4*second;
        for (int i = 0; i < shots; ++i)
            launch(from, polar(Tau * i / shots + frame * .029f), art, damage, first ? 6 : 3,
                first ? 308.f : 440.f, 24 * stats.size);
        if (hidden) ground(from, 141*stats.size, art, damage/2, ticks(2.2f));
        break;
    }
    case Art::Staff:
    {
        Pointf last = from;
        Enemy* next = &target;
        const int steps = (3 + rank + extra + 2*first) * (ultimate ? 2 : 1);
        constexpr int maxBonus = ManualMax + 2 + 1 + 1 + 2; // Volley, bow, prince, trait, long reach.
        const float reach = (first ? 330.f : 210.f)*stats.size;
        std::array<int, (3 + ArtMax + maxBonus) * 2> seen{};
        assert(steps <= int(seen.size()));
        for (int i = 0; i < steps && next; ++i)
        {
            seen[i] = next->serial;
            strike(*next, art, damage + i * (second ? 6 : 3), 0, next->position-last);
            if (hidden && i%4 == 3) pulse(next->position, 110*stats.size, art, damage, 3.f);
            show(Visual::Chain, last, art, 0, 13, next->position);
            last = next->position;
            next = nullptr;
            float best = reach*reach;
            crowd.within(last, reach, [&](Enemy& e) {
                const float d2 = lengthSquared(e.position - last);
                if (d2 >= best || std::ranges::contains(std::span(seen).first(i + 1), e.serial)) return;
                next = &e;
                best = d2;
            });
        }
        if (ultimate) pulse(last, 118 * stats.size, art, damage, 4.f);
        break;
    }
    case Art::Thunder:
    {
        const float radius = (92.f + 8 * rank) * stats.size * (first ? 1.4f : second ? .8f : 1.f);
        show(Visual::Chain, target.position - Pointf{0, 500}, art, 0, 15, target.position);
        pulse(target.position, radius, art, damage, 3.f);
        if (hidden) ground(from, radius*1.2f, art, damage, 8);
        if (ultimate)
            for (int i : {1, 2}) ground(target.position, radius, art, damage, i * 11);
        break;
    }
    case Art::Count: std::unreachable();
    }
}

void Combat::retireMissiles()
{
    std::erase_if(missiles, [](const auto& shot) { return shot.life <= 0; });
    deflected_ = false;
}

void Combat::updateMissiles()
{
    fragments_.clear();
    for (auto& shot : missiles)
    {
        if (!shot.life) continue;
        --shot.life;
        if (shot.returning && shot.life == ReturnFrame)
        {
            shot.contacts = {};
            shot.hits = 0;
            shot.pierce = 16;
        }
        if (shot.returning && shot.life <= ReturnFrame)
        {
            const auto delta = player.position - shot.position;
            if (lengthSquared(delta) < 16 * 16)
            {
                shot.life = 0;
                continue;
            }
            shot.velocity = direction(delta) * 14.f;
        }
        shot.previous = shot.position;
        shot.position += shot.velocity;
        if (shot.art == Art::Count)
        {
            if (world.wallAt(shot.position, 2))
            {
                shot.life = 0;
                show(Visual::Impact, shot.position, Art::Count, 18, 12);
                continue;
            }
            if (reflect(shot)) continue;
            // Sweep in the hero's moving frame, including the fast step of a dash.
            if (Battle::battlePointSegmentWithinRadius({}, shot.previous - player.previous,
                shot.position - player.position, Player::Radius + shot.radius, false))
            {
                wound(shot.damage, Counter::Mirror);
                show(Visual::Impact, shot.position, Art::Count, 28, 12);
                shot.life = 0;
            }
            continue;
        }
        if (shot.art == Art::Flames && build.evolved(Art::Flames) && shot.life % 15 == 0)
            ground(shot.position, 56, shot.art, shot.damage / 2, ticks(1.2f));
        crowd.within(shot.position, shot.radius, [&](Enemy& enemy) {
            if (!shot.pierce || std::ranges::contains(shot.contacts, enemy.serial)) return;
            shot.contacts[shot.hits++] = enemy.serial;
            --shot.pierce;
            const auto form = build.form(shot.art);
            const float push = shot.art == Art::Fist ? (form == Form::First ? 12.f : 6.f) :
                shot.art == Art::Dragon ? (form == Form::First ? -6.f : form == Form::Second ? 16.f : 8.f) : 1.f;
            strike(enemy, shot.secondary ? Art::Count : shot.art, shot.damage, push, shot.velocity);
            if (shot.hits == 1 || enemy.strong()) show(Visual::Impact, enemy.position, shot.art, 35, 11);
            if (shot.art == Art::Fist && build.evolved(Art::Fist) && shot.hits == 1)
                pulse(enemy.position, 98 * build.stats().size, shot.art, shot.damage, 3.f);
            if (shot.art == Art::Fist && form == Form::Hidden && shot.hits == 1)
                pulse(enemy.position + direction(shot.velocity)*82, 127*build.stats().size, shot.art, shot.damage, 5.f);
            if (shot.split && shot.hits == 1)
            {
                if (auto* other = crowd.nearest(enemy.position, 360, true))
                {
                    Pointf aim = direction(other->position - shot.position);
                    if (!aim.x && !aim.y) aim = direction(shot.velocity);
                    fragments_.push_back({shot.position, aim * 10, shot.art, shot.damage, shot.radius, 42,
                        3 + 3*(expedition.page == Stage::Summit) + build.value(Gear::Rainbow)});
                }
            }
        });
        if (!shot.pierce && (!shot.returning || shot.life <= ReturnFrame)) shot.life = 0;
    }
    retireMissiles();
    for (const auto& fragment : fragments_)
    {
        if (missiles.size() == MissileLimit) break;
        missiles.push_back(fragment);
    }
}

void Combat::updateFields()
{
    // A counter may add a fire field. Its first damage tick belongs to the
    // next step, just like a field created by a cast at the end of this step.
    const auto active = fields.size();
    for (std::size_t i = 0; i < active; ++i)
    {
        auto& field = fields[i];
        if (field.follows) field.position = player.position;
        --field.life;
        if (field.hostile)
        {
            if (field.life) continue;
            if (lengthSquared(field.position - player.position) < field.radius * field.radius)
                wound(field.damage, Counter::Quake);
            show(Visual::Ring, field.position, Art::Count, field.radius, 22);
        }
        else if (field.art == Art::Venom || field.art == Art::Flames)
        {
            if ((field.duration - field.life) % 18 != 1) continue;
            crowd.within(field.position, field.radius, [&](Enemy& e) {
                strike(e, field.relic ? Art::Count : field.art, field.damage);
            });
        }
        else if (!field.life)
        {
            pulse(field.position, field.radius, field.art, field.damage, 10.f);
            if (field.art == Art::Stars)
                deflect(field.position, field.radius);
            if (field.art == Art::Thunder)
                show(Visual::Chain, field.position - Pointf{0, 500}, field.art, 0, 15, field.position);
        }
    }
    std::erase_if(fields, [](const auto& field) { return !field.life; });
}

void Combat::burst(Art art, int count, int damage, bool passive)
{
    for (int i = 0; i < count; ++i)
        launch(player.position, polar(i*Tau/count + frame*.07f), art, damage, 4, 510, 22, false, false, passive);
}

void Combat::passiveTechniques()
{
    const int power = 20 + player.level;
    if (player.landed)
    {
        if (build.has(Trait::Flow)) player.cooldown.fill(0);
        if (const int count = build.value(Gear::Flute))
        {
            const bool full = build.pieces(Suit::Wind) == 3;
            burst(Art::Meridians, count*(full ? 2 : 1), power);
            if (full) deflect(player.position, 208);
        }
    }
    if (frame % ticks(4) == 0 && build.pieces(Suit::Snow) == 3)
        freeze(player.position, 190, ticks(.6f), power);
    if (build.form(Art::Bell) == Form::Hidden && frame % ticks(2) == 0)
        burst(Art::Bell, bellCount(), build.damage(Art::Bell, build.rank(Art::Bell)), false);
    for (auto& e : crowd.enemies)
    {
        if (!e.poison || e.hp <= 0) continue;
        if ((e.poison-1) % TickRate == 0)
        {
            strike(e, Art::Count, e.poisonDamage);
            show(Visual::Impact, e.position, Art::Venom, 23, 9);
        }
        // A kill on the final tick still counts as a poisoned death.
        if (e.hp > 0) --e.poison;
    }
}

void Combat::pageTechnique()
{
    const int damage = 30 + player.level * 2;
    switch (expedition.page)
    {
    case Stage::Bamboo:
        if (player.landed) pulse(player.position, 165, Art::Swords, damage, 9, true);
        break;
    case Stage::Peach:
        if (frame % ticks(6) == 0) burst(Art::Meridians, 12, damage);
        break;
    case Stage::Sanctum:
        if (player.hp * 2 < build.stats().life && frame % ticks(3) == 0)
        {
            restore(4);
            pulse(player.position, 185, Art::Flames, damage, 3, true);
        }
        break;
    default: break; // Other pages modify injury, piercing or mastery directly.
    }
}

void Combat::advance()
{
    advanceBodies();
    if (numberDelay_) --numberDelay_;
    for (auto& effect : effects) --effect.life;
    std::erase_if(effects, [](const auto& effect) { return !effect.life; });
    updateFields();
    advanceWave();
    updateMissiles();
    if (player.hp <= 0) return;
    still_ = lengthSquared(player.position-player.previous) < .001f ? still_+1 : 0;
    passiveTechniques();
    pageTechnique();
    for (int i = 0; i < id(Art::Count); ++i)
    {
        const Art art = Art(i);
        const int rank = build.rank(art);
        if (!rank) continue;
        auto& delay = player.cooldown[i];
        if (delay && --delay) continue;
        const float range = castRange(art);
        const bool preferStrong = art == Art::Thunder || art == Art::Dragon;
        auto* target = crowd.nearest(player.position, range, preferStrong);
        if (!target)
        {
            delay = 4;
            continue;
        }
        cast(art, *target, range);
        // A follow-up can find a new target if the first strike killed its
        // victim. It cannot recursively advance either attack counter.
        if (build.has(Relic::Twins) && ++twinCasts_ % 4 == 0)
            if (auto* next = crowd.nearest(player.position, range, preferStrong)) cast(art, *next, range);
        if (build.has(Trait::Echo) && ++echoCasts_ % 5 == 0) burst(Art::Bell, 8, 20 + player.level);
        delay = build.cooldown(art, rank);
    }
    // Landing and cast effects happen after the missile update. Clear these
    // arrows before drawing their trails or lighting the environment.
    if (deflected_) retireMissiles();
}
} // namespace KysChess::Swarm
