#include "SwarmCombat.h"
#include "battle/BattleEffectCommandSystem.h"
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
using Battle::BattleContactChange;
using Battle::BattleEffectCommandSystem;
using Battle::BattleStatusSystem;
namespace
{
constexpr float Tau = 2 * std::numbers::pi_v<float>;
constexpr int MissileLimit = 640;
constexpr int FieldLimit = 160;
constexpr int HazardLimit = 64;
constexpr int LootLimit = 640;
constexpr int EffectLimit = 360;
constexpr int ReturnFrame = ticks(.78f);

void setAppearance(Battle::BattleRuntimeUnitRecord& unit, Appearance look)
{
    unit.realRoleId = look.role;
    unit.headId = look.head;
    unit.fighterId = look.fighter;
}

EffectSourceBinding magic(const Battle::BattleRuntimeUnitRecord& source, int magicId)
{
    return {EffectSourceKind::Magic, magicId, source.id, source.team};
}

void immobilize(Enemy& enemy, const Player& player, BattleStatusKind kind, int frames)
{
    BattleStatusSystem::apply(*enemy.unit, {.status = kind, .durationFrames = frames,
        .stack = EffectStackPolicy::Refresh}, {.binding = {.ownerUnitId = player.unit->id}});
}

void shield(Battle::BattleRuntimeUnitRecord& unit, BattleResource resource, int amount)
{
    BattleEffectCommandSystem::changeResource(unit, resource, ResourceChangeKind::RefreshToAtLeast, amount);
}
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
        if (enemy.unit->vitals.hp <= 0) continue;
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

Combat::Combat(Expedition start, const Table<Perk, int>& perks, const Catalog& content,
    Techniques links) : Combat(start, perks, content, std::move(links), World(start)) {}

Combat::Combat(Expedition start, const Table<Perk, int>& perks, const Catalog& content,
    Techniques links, World layout) :
    catalog(content), expedition(start), random(start.seed),
    build(start.hero, perks, start.page, start.legacy, start.studies, start.masteryCount), world(std::move(layout)),
    battle(Crowd::Capacity + 2, start.seed), links_(std::move(links)), bound_(links_.skills.size()),
    equipped_(links_.equipment.size()), tags_(catalog.chess.attackTags())
{
    player.unit = &battle.enter(0, build.stats().life);
    setAppearance(*player.unit, catalog.heroes[id(start.hero)]);
    // Arrows and traps can outlive their caster. Give these hazards a permanent owner.
    hazards_ = &battle.enter(1, 1);
    for (const auto& rule : links_.venomTrap) battle.bind(magic(*hazards_, catalog.move(Art::Venom).ID), rule);
    for (const auto& rule : links_.bladeTrap) battle.bind(magic(*hazards_, catalog.move(Art::Blade).ID), rule);
    targets_.resize(Crowd::Capacity + 2);
    refreshBuild();
    record.level = player.level;
    record.finds.largestSet = build.largestSet();
    crowd.enemies.reserve(Crowd::Capacity);
    missiles.reserve(MissileLimit);
    fields.reserve(FieldLimit + HazardLimit);
    effects.reserve(EffectLimit);
    bodies.reserve(BodyLimit);
    loot.reserve(LootLimit);
}

void Combat::refreshBuild()
{
    refreshDefenses();
    const auto& hero = *player.unit;
    for (std::size_t i = 0; i < links_.skills.size(); ++i)
    {
        const auto& link = links_.skills[i];
        if (bound_[i] || !link.unlocked(build)) continue;
        for (const auto& rule : link.rules) battle.bind(magic(hero, catalog.move(link.art).ID), rule);
        bound_[i] = true;
    }
    build.setActiveLinks(int(std::ranges::count(bound_, true)));
    for (std::size_t i = 0; i < links_.equipment.size(); ++i)
    {
        const auto& link = links_.equipment[i];
        const auto rank = link.rank(build);
        if (rank == equipped_[i]) continue;
        const auto source = link.source(catalog, hero.id, hero.team);
        if (equipped_[i]) battle.removeEquipment(source);
        if (rank)
            for (const auto& rule : link.rules[rank - 1]) battle.bind(source, rule, link.emitterOnly);
        equipped_[i] = rank;
    }
    syncRecord();
}

void Combat::syncRecord()
{
    record.fistDamage = player.damage[id(Art::Fist)];
    record.artsLearned = build.artCount();
    record.artsMaxed = 0;
    record.evolvedMask = 0;
    record.activeHarmonies = 0;
    for (int i = 0; i < id(Art::Count); ++i)
    {
        const auto art = Art(i);
        if (build.rank(art) >= ArtMax) ++record.artsMaxed;
        if (build.evolved(art)) record.evolvedMask |= 1 << i;
        if (build.harmonious(art)) ++record.activeHarmonies;
    }
    record.innersMaxed = 0;
    record.innerMask = 0;
    for (int i = 0; i < id(InnerSkill::Count); ++i)
    {
        const int r = build.rank(InnerSkill(i));
        if (r > 0) record.innerMask |= 1 << i;
        if (r >= InnerMax) ++record.innersMaxed;
    }
    record.activeLinks = std::max(record.activeLinks, build.activeLinks());
    record.hasTaixuanMax = build.rank(InnerSkill::Insight) >= InnerMax;
    record.hasStudentTrait = build.has(Trait::Student);
    record.hasTwinsRelic = build.has(Relic::Twins);
    record.hasKeyAndBomb = build.has(Relic::Key) && build.has(Relic::Fire);
    record.hasPairing = build.pairing() != Pairing::Count;
    record.hasAllGearSlots = true;
    for (int s = 0; s < id(Slot::Count); ++s)
        if (!build.worn(Slot(s))) record.hasAllGearSlots = false;
    record.hasFullSuit3 = build.largestSet() >= 3;
    record.hasFullGradeSuit = false;
    if (record.hasFullSuit3)
    {
        bool allMax = true;
        for (int s = 0; s < id(Slot::Count); ++s)
            if (build.worn(Slot(s)).rank < GearMax) allMax = false;
        record.hasFullGradeSuit = allMax;
    }
    record.hasBloodArt = build.rank(Art::Blood) > 0;
    record.hasNineYang = build.rank(InnerSkill::Force) > 0;
}

float Combat::heroMoveMultiplier() const
{
    if (expedition.hero == Hero::Prince && frame < heroBuffUntil_) return 1.25f;
    if (expedition.hero == Hero::Outcast && player.unit->vitals.hp * 2 < build.stats().life) return 1.20f;
    return 1.f;
}

void Combat::onStrongKill()
{
    if (expedition.hero == Hero::Wanderer) ++heroStacks_;
}

void Combat::onHealerVenomKill()
{
    if (++heroCounter_ % 5 == 0)
    {
        restore(2);
        playerCue(BattleCommonVfx::CueHeal);
    }
}

void Combat::healerVenomSpread(Pointf center)
{
    const auto venomCast = battle.multiHit(*player.unit, catalog.move(Art::Venom).ID);
    crowd.within(center, 105, [&](Enemy& near) {
        strike(near, Art::Venom, 12 + player.level, 0.f, near.position - center, venomCast);
    });
    show(Visual::Ring, center, Art::Venom, 105, 14);
}

bool Combat::onBeggarKill()
{
    return ++heroCounter_ % 25 == 0;
}

void Combat::beggarWarcry()
{
    pulse(player.position, 185, Art::Dragon, 35 + player.level * 2, 13.f);
    crowd.within(player.position, 185, [&](Enemy& e) {
        if (!e.strong()) immobilize(e, player, BattleStatusKind::Stun, ticks(.6f));
    });
}

void Combat::spawn(Enemy enemy, int hp, Appearance look)
{
    auto& unit = battle.enter(1, hp);
    unit.motion.position = enemy.position;
    setAppearance(unit, look);
    unit.damage.controlImmune = enemy.strong();
    if (enemy.kind == Kind::Boss) unit.damage.minimumHp = hp * 2 / 3;
    if (enemy.kind == Kind::Guard || (enemy.kind == Kind::Champion && enemy.faction().style == ChampionStyle::Sword)
        || (enemy.kind == Kind::Elite && enemy.faction().formation == Formation::Wall))
        shield(unit, BattleResource::Shield, hp / 4);
    enemy.unit = &unit;
    crowd.enemies.push_back(enemy);
}

void Combat::rout(Enemy& enemy)
{
    enemy.post = {};
    enemy.winding = enemy.charging = 0;
    immobilize(enemy, player, BattleStatusKind::Stun, ticks(.6f));
}

void Combat::show(Visual kind, Pointf from, Art art, float radius, int duration, Pointf to, float slope)
{
    if (effects.size() >= EffectLimit) return;
    // A burst can land several blades on the same spot in one step.
    // Keep the first contact there, including its light, until it has opened.
    if (kind == Visual::Impact)
        for (auto it = effects.rbegin(); it != effects.rend() && it->duration - it->life < 5; ++it)
            if (it->kind == kind && it->art == art && lengthSquared(it->position - from) < 32 * 32) return;
    effects.push_back({kind, from, to, art, radius, duration, duration, slope});
}

void Combat::restore(int amount)
{
    auto& life = player.unit->vitals;
    life.maxHp = build.stats().life;
    life.hp = std::min(life.hp, life.maxHp);
    const int before = life.hp;
    if (amount > 0) battle.heal(*player.unit, amount);
    if (expedition.hero == Hero::Simpleton && life.hp > before && frame >= heroCooldown_) pendingShift_ = true;
}

void Combat::medicine(int amount)
{
    if (std::ranges::any_of(player.unit->status.statuses, Battle::isNegativeBattleStatus,
        &Battle::BattleStatusContribution::kind))
    {
        battle.cleanse(*player.unit);
        playerCue(BattleCommonVfx::CueCleanse);
    }
    restore(amount);
}

void Combat::refreshDefenses()
{
    auto& hero = *player.unit;
    auto& defense = hero.damage;
    defense.hurtInvincFrames = build.has(Relic::Robe) ? ticks(.95f) : ticks(.64f);
    defense.lethalRecovery.reset();
    if (expedition.hero == Hero::Trickster && frame >= heroCooldown_)
        defense.lethalRecovery = Battle::BattleLethalRecovery{100, std::max(1, build.stats().life / 4), ticks(1.5f)};
    else if (expedition.hero == Hero::Outcast && !heroRevived_)
        defense.lethalRecovery = Battle::BattleLethalRecovery{100, std::max(1, build.stats().life * 3 / 10), ticks(2.f)};
    else if (build.has(Relic::Snow) && !player.revived)
        defense.lethalRecovery = Battle::BattleLethalRecovery{100, build.stats().life / 2, ticks(3)};
    const int rank = build.rank(InnerSkill::Tenacity);
    if (rank && (rank > tenacity_ || frame >= nextShield_))
    {
        tenacity_ = rank;
        nextShield_ = frame + ticks(8);
        if (hero.shield < rank * 6)
        {
            shield(hero, BattleResource::Shield, rank * 6);
            playerCue(BattleCommonVfx::StatusGuard);
        }
    }
}

int Combat::deflect(Pointf center, float radius)
{
    // The incoming missile may itself trigger this counter. Retire it during
    // the normal compaction pass without invalidating the current iteration.
    int count{};
    for (auto& shot : missiles)
        if (shot.life > 0 && shot.art == Art::Count && lengthSquared(shot.position-center) <= radius*radius)
        {
            shot.life = 0;
            deflected_ = true;
            ++count;
        }
    return count;
}

void Combat::freeze(Pointf center, float radius, int duration, int damage)
{
    crowd.within(center, radius, [&](Enemy& e) { immobilize(e, player, BattleStatusKind::Ice, duration); });
    if (damage) pulse(center, radius, Art::Frost, damage, 2);
    else show(Visual::Flash, center, Art::Frost, radius, 24);
}

bool Combat::wound(int damage, Counter source, BattleStatusKind affliction)
{
    if (player.unit->vitals.hp <= 0) return false;
    if (player.unit->invincible)
    {
        // The grace period after landing and all other immunity grant no move.
        if ((player.dash || player.landed) && !player.borrowedThisDash && player.held == Counter::Count)
        {
            player.held = source;
            player.borrowedPower = damage;
            player.borrowedThisDash = true;
            playerCue(BattleCommonVfx::StatusMana);
            if (expedition.hero == Hero::Prince)
            {
                heroBuffUntil_ = frame + ticks(2.f);
                const int boltPower = 24 + player.level * 2;
                const auto* nearest = crowd.nearest(player.position, 520, true);
                Pointf aim = nearest ? direction(nearest->position - player.position) : player.heading;
                if (!aim.x && !aim.y) aim = player.heading;
                for (int i : {-1, 0, 1})
                {
                    auto shot = aim;
                    shot.rotate(i * .22f);
                    launch(player.position, shot, Art::Meridians, boltPower, 4, 720, 18 * build.stats().size, {});
                }
            }
        }
        return false;
    }
    refreshDefenses();
    auto& hero = *player.unit;
    hero.motion.position = player.position;
    const bool parry = hero.status.has(BattleStatusKind::SwordGuard);
    const auto action = affliction == BattleStatusKind::Poison ? Art::Venom :
        affliction == BattleStatusKind::Bleed ? Art::Blade : Art::Count;
    const auto cast = battle.singleHit(*hazards_, action == Art::Count ? -1 : catalog.move(action).ID);
    const auto hit = battle.hit(hero, {.cast = cast, .power = damage,
        .reductionPct = int(std::round(build.stats().protection * 100))});
    for (const auto& change : battle.changes())
    {
        if (change.unitId != hero.id) continue;
        if (change.kind == BattleContactChange::Kind::Applied)
        {
            if (change.status == BattleStatusKind::Poison) record.gotPoisoned = true;
            if (change.status == BattleStatusKind::Bleed) record.gotBleed = true;
            playerCue(BattleCommonVfx::StatusApplied);
        }
        else if (change.kind == BattleContactChange::Kind::Protected)
            playerCue(BattleCommonVfx::StatusGuard);
    }
    if (parry && !hero.status.has(BattleStatusKind::SwordGuard))
        playerCue(BattleCommonVfx::CueSword);
    const bool hurt = receiveWound(hit);
    flushHeroReactions();
    if (!hurt) return false;
    retaliate();
    return true;
}

bool Combat::receiveWound(const Battle::BattleContactDamage& hit)
{
    auto& hero = *player.unit;
    const auto& damage = hit.result;
    if (damage.shieldAbsorbed && !hero.shield)
    {
        playerCue(BattleCommonVfx::StatusBreak);
        if (expedition.hero == Hero::Master) shieldBroke_ = true;
    }
    if (!damage.finalHpDamage && !damage.recoverySucceeded) return false;
    player.lastWound = frame;
    if (expedition.hero == Hero::Simpleton && frame >= heroCooldown_) pendingShift_ = true;
    if (damage.recoverySucceeded)
    {
        record.anyRevived = true;
        if (expedition.hero == Hero::Trickster && frame >= heroCooldown_)
        {
            heroCooldown_ = frame + ticks(45);
            hero.damage.lethalRecovery.reset();
            player.dash = ticks(.23f);
            player.dashDelay = 0;
            playerCue(BattleCommonVfx::CuePositive);
        }
        else if (expedition.hero == Hero::Outcast && !heroRevived_)
        {
            heroRevived_ = true;
            hero.damage.lethalRecovery.reset();
            outcastReviveWave_ = true;
            playerCue(BattleCommonVfx::CueHeal);
        }
        else
        {
            player.revived = true;
            playerCue(BattleCommonVfx::CueHeal);
        }
    }
    if (build.has(Relic::Pill) && frame >= nextPill_ && hero.alive && hero.vitals.hp*10 < hero.vitals.maxHp*3)
    {
        medicine(35);
        nextPill_ = frame + ticks(25);
        playerCue(BattleCommonVfx::CueHeal);
    }
    return true;
}

void Combat::flushHeroReactions()
{
    if (shieldBroke_)
    {
        shieldBroke_ = false;
        pulse(player.position, 190, Art::Taiji, 35 + player.level * 2, 12.f);
        deflect(player.position, 190);
    }
    if (outcastReviveWave_)
    {
        outcastReviveWave_ = false;
        pulse(player.position, 210, Art::Blood, 45 + player.level * 2, 16.f);
    }
}

void Combat::retaliate()
{
    if (build.has(Relic::Thorn))
    {
        ++record.thornHits;
        pulse(player.position, 156, Art::Count, 100, 14.f);
    }
    if (build.has(Trait::Resolve))
    {
        player.dashDelay = 0;
        deflect(player.position, 186);
        show(Visual::Flash, player.position, Art::Meridians, 186, 16);
    }
    if (const int power = build.value(Gear::Seal))
    {
        const bool full = build.pieces(Suit::Iron) == 3;
        pulse(player.position, 175, Art::Flames, power*(full ? 2 : 1), 8.f);
        if (full) ground(player.position, 144, Art::Flames, power/3, ticks(2));
    }
    if (const int duration = build.value(Gear::Fur)) freeze(player.position, 181, duration);
    if (expedition.page == Stage::Snow)
    {
        freeze(player.position, 218, ticks(1));
        deflect(player.position, 218);
    }
}

void Combat::dash()
{
    ++record.dashes;
    takeoff_ = player.position;
    player.dash = ticks(.23f);
    player.borrowedThisDash = false;
    player.unit->invincible = std::max(player.unit->invincible, ticks(.38f));
    player.dashDelay = build.stats().dashDelay;
    if (build.has(Relic::Robe) && player.unit->status.statusShield < 90)
    {
        shield(*player.unit, BattleResource::StatusShield, 90);
        playerCue(BattleCommonVfx::StatusGuard);
    }
    if (build.has(Relic::Gourd)) cloud(player.position, 125, 24, ticks(5), {.relic = Relic::Gourd});
    if (build.pairing() == Pairing::Blaze)
        ground(player.position, 144, Art::Flames, build.value(Gear::Seal)/3, ticks(2));
    if (expedition.hero == Hero::Fox) foxTakeoff_ = true;
    if (expedition.hero == Hero::Invincible)
    {
        const auto before = missiles.size() + fragments_.size();
        burst(Art::Swords, 6, 22 + player.level * 2);
        if (missiles.size() + fragments_.size() > before) ++record.needleDashes;
    }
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
    wave = ReturnWave{{player.position, forward, range, tags_.fan.slope,
        slash ? power * 2 : power, ticks(move == Counter::Mirror ? .58f : .4f)}, move};
    ++returns;
    ++record.counters;
    record.counterMask |= 1 << id(move);
    if (expedition.hero == Hero::Swordsman)
    {
        player.dashDelay = 0;
        heroBuffUntil_ = frame + ticks(2.5f);
        BattleStatusSystem::apply(*player.unit, {.status = BattleStatusKind::SwordGuard,
            .durationFrames = ticks(2.5f), .stack = EffectStackPolicy::Refresh},
            {.binding = {.ownerUnitId = player.unit->id}});
        playerCue(BattleCommonVfx::CueSword);
    }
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
        if (quake) immobilize(enemy, player, BattleStatusKind::Stun, ticks(.8f));
    });
}

void Combat::advancePalms()
{
    std::erase_if(palms, [](const PalmWave& palm) { return palm.age == palm.duration; });
    for (auto& palm : palms)
    {
        if (++palm.age <= 0) continue;
        const float inner = palm.radius({0}), outer = palm.radius();
        crowd.within(palm.origin, outer, [&](Enemy& enemy) {
            if (!Battle::battleWaveContacts(Battle::BattleAttackForm::Fan, palm.origin, palm.forward,
                inner, outer, enemy.radius, enemy.position, palm.slope)) return;
            // The advancing edge may stay on a body for several steps. An overlapping
            // second palm gets its own contacts, even when cast on the same step.
            if (std::ranges::contains(palm.contacts, enemy.serial)) return;
            palm.contacts.push_back(enemy.serial);
            strike(enemy, Art::Dragon, palm.power, palm.push, enemy.position - palm.origin, palm.cast);
            if (enemy.strong()) show(Visual::Impact, enemy.position, Art::Dragon, 42, 12);
        });
    }
}

bool Combat::reflect(Missile& shot)
{
    if (!wave || wave->move != Counter::Mirror) return false;
    const auto contact = Battle::battleRingIntercept(wave->origin, wave->radius({0}), wave->radius(),
        shot.previous, shot.position);
    if (!contact) return false;
    // Convert in place, even at the missile cap. The reflected head starts on the painted crest.
    const int damage = shot.damage * 3 + wave->power / 2;
    shot = {*contact, -direction(shot.velocity) * 10.f, Art::Meridians, damage, 15, ticks(1.2f), 3};
    ++record.reflected;
    show(Visual::Impact, *contact, Art::Meridians, 34, 12);
    return true;
}

void Combat::knockAway(const Enemy& enemy)
{
    // Keep landing poses out of the active crowd and the short-lived impact effect budget.
    const auto force = Battle::deathKickVelocity(enemy.impact, enemy.finalDamage);
    const Fallen body{enemy.position, force, enemy.unit->fighterId, enemy.kind, Battle::FallenFacing::fromImpact(force),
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

void Combat::strike(Enemy& enemy, Art art, int damage, float push, Pointf incoming, Battle::BattleContactCast cast,
    const std::optional<EffectSourceBinding>& emitter)
{
    if (enemy.unit->invincible) return;
    const auto& stats = build.stats();
    const bool hurt = player.unit->vitals.hp * 2 < stats.life;
    const bool fury = hurt && build.has(Trait::Fury);
    float boost = build.has(Relic::Wine) && hurt ? 1.65f : 1.f;
    if (art != Art::Count && enemy.unit->status.has(BattleStatusKind::Poison))
        boost *= 1.f + .25f * build.rank(InnerSkill::Toad);
    if (enemy.unit->vitals.hp * 2 < enemy.unit->vitals.maxHp)
        boost *= 1.f + .18f * build.rank(InnerSkill::SacredFire);
    if (frame < reversalUntil_) boost *= 1.f + .20f * build.rank(InnerSkill::Reversal);
    if (build.has(Trait::Still) && still_ >= TickRate) boost *= 1.42f;
    if (build.has(Trait::Ambush) && enemy.unit->vitals.hp == enemy.unit->vitals.maxHp) boost *= 1.75f;
    if (build.pairing() == Pairing::Venom && enemy.unit->status.has(BattleStatusKind::Poison)) boost *= 1.4f;
    constexpr float closeRange = 4 * 36.f;
    if (build.pairing() == Pairing::Brawl && lengthSquared(enemy.position-player.position) <= closeRange*closeRange)
        boost *= 1.35f;
    if (enemy.chilled())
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
    if (expedition.hero == Hero::Wanderer && heroStacks_) boost *= 1.f + .03f * heroStacks_;
    if (expedition.hero == Hero::Beggar && nearbyEnemies_) boost *= 1.f + .02f * std::min(20, nearbyEnemies_);
    if (expedition.hero == Hero::Monk)
        boost *= 1.f + .01f * std::min(35, std::max(0, (frame - player.lastWound) / TickRate));
    if (expedition.hero == Hero::Simpleton && !record.rerollsUsed)
        boost *= 1.f + .02f * player.level;
    auto& target = *enemy.unit;
    auto& hero = *player.unit;
    target.motion.position = enemy.position;
    hero.motion.position = player.position;
    if (!cast.valid()) cast = battle.singleHit(hero, art == Art::Count ? -1 : catalog.move(art).ID);
    const int critMult = expedition.hero == Hero::Swordmaiden ? (fury ? 340 : 260) : (fury ? 300 : 200);
    const auto hit = battle.hit(target, {.cast = cast, .power = std::max(1, int(damage * boost * stats.power)),
        .criticalChancePct = stats.critical + 40*fury, .criticalMultiplierPct = critMult, .emitter = emitter});
    const auto impact = lengthSquared(incoming) > .001f ? incoming : enemy.position - player.position;
    receive(enemy, art, hit, impact);
    if (hit.criticalMultiplier > 0 && expedition.hero == Hero::Swordmaiden && art != Art::Count
        && random.nextInt(ChessRngStream::BattleSeed, 4) == 0)
    {
        auto aim = direction(enemy.position - player.position);
        if (!aim.x && !aim.y) aim = player.heading;
        launch(player.position, aim, Art::Swords, std::max(12, damage * 2 / 3), 5, 820, 16 * stats.size, {});
    }
    if (!target.alive || hit.result.blocked()) return;
    if (!enemy.strong() && art != Art::Count && build.harmonious(art))
    {
        if (art == Art::Dragon) immobilize(enemy, player, BattleStatusKind::Stun, ticks(.5f));
        if (art == Art::Bell || art == Art::Sun)
            immobilize(enemy, player, BattleStatusKind::Ice, ticks(art == Art::Bell ? .5f : 1.f));
    }
    if (enemy.strong() && std::ranges::any_of(battle.changes(), [&](const auto& change) {
            return change.unitId == target.id && change.kind == BattleContactChange::Kind::Applied;
        }))
        enemy.cues.trigger(BattleCommonVfx::StatusApplied, frame);
    if (push && !enemy.charging)
        enemy.momentum += direction(impact) * (push * (enemy.strong() ? .15f : 1.f));
}

void Combat::receive(Enemy& enemy, Art art, const Battle::BattleContactDamage& hit, Pointf impact)
{
    const auto& damage = hit.result;
    auto& target = *enemy.unit;
    if (damage.shieldAbsorbed && !target.shield) enemy.cues.trigger(BattleCommonVfx::StatusBreak, frame);
    if (!damage.finalHpDamage) return;
    if (hit.criticalMultiplier > 0) ++record.crits;
    if (art != Art::Count) player.damage[id(art)] += damage.finalHpDamage;
    const bool poison = damage.damageKind == BattleDamageKind::Poison;
    if (damage.killed)
    {
        enemy.finalDamage = damage.finalHpDamage;
        enemy.impact = impact;
        enemy.diedPoisoned = poison || art == Art::Venom || target.status.has(BattleStatusKind::Poison);
        if (enemy.kind == Kind::Boss)
            record.halfHpBossKill = player.unit->vitals.hp * 2 < build.stats().life;
    }
    else if (target.damage.minimumHp && target.vitals.hp == target.damage.minimumHp)
    {
        ++enemy.phase;
        target.damage.minimumHp = target.vitals.maxHp * (2 - enemy.phase) / 3;
        target.invincible = ticks(2.8f);
        enemy.cooldown = 1;
        show(Visual::Flash, enemy.position, Art::Count, 180, 36);
    }
    const bool tick = poison || damage.damageKind == BattleDamageKind::Bleed;
    if (tick && enemy.strong()) enemy.cues.trigger(BattleCommonVfx::StatusTick, frame);
    enemy.flash = tick ? 3 : 7;

    // Spend the crowd budget on new targets. Hits on a visible target can
    // still merge. Serial numbers outlive the battle roster's recycled slots.
    const bool pending = std::ranges::contains(numbers, enemy.serial, &BattleTextEffect::FollowUnitId);
    if (!pending && !enemy.strong() && numberDelay_) return;
    const Color ink = hit.criticalMultiplier ? Color{244, 204, 129, 255} : Color{235, 229, 211, 255};
    addBattleDamageNumber(numbers, {enemy.serial, enemy.position, target.vitals.maxHp, damage.finalHpDamage,
        hit.criticalMultiplier, 23, ink}, BattleDamageTextStyle::Compact);
    if (!pending) numberDelay_ = 5;
}

void Combat::beginStep()
{
    refreshDefenses();
    const auto hits = battle.advance();
    if (hits.empty()) return;
    // The crowd is compacted after drops. Rebuild the ID lookup only on frames
    // with periodic damage, before any retaliation can enqueue fresh contacts.
    for (auto& enemy : crowd.enemies) targets_[enemy.unit->id] = &enemy;
    bool wounded{};
    for (const auto& hit : hits)
    {
        if (hit.result.defenderId == player.unit->id)
        {
            if (receiveWound(hit))
            {
                wounded = true;
                playerCue(BattleCommonVfx::StatusTick);
            }
            continue;
        }
        auto& enemy = *targets_[hit.result.defenderId];
        Art art = Art::Count;
        if (hit.source && hit.source->kind == EffectSourceKind::Magic)
            art = catalog.artForMagic(hit.source->sourceId);
        receive(enemy, art, hit, enemy.position - player.position);
    }
    if ((wounded || shieldBroke_ || outcastReviveWave_) && player.unit->alive)
    {
        crowd.index(player.position);
        flushHeroReactions();
        if (wounded) retaliate();
    }
}

int Combat::pulse(Pointf center, float radius, Art art, int damage, float push, const Battle::BattleContactCast& cast)
{
    int hit{};
    crowd.within(center, radius, [&](Enemy& enemy) {
        strike(enemy, cast.valid() ? art : Art::Count, damage, push, enemy.position-center, cast);
        ++hit;
    });
    show(Visual::Ring, center, art, radius, 19);
    return hit;
}

void Combat::drawIn(Pointf center, float radius, Art art)
{
    crowd.within(center, radius, [&](Enemy& e) {
        if (!e.strong() && !e.charging) e.momentum += direction(center - e.position) * 6.f;
    });
    show(Visual::Ring, center, art, radius, 14);
}

void Combat::explode(Pointf center)
{
    ++record.bombBursts;
    pulse(center, 91, Art::Flames, 45, 2.f);
}

void Combat::spill(Pointf center, Art art)
{
    if (art == Art::Venom) cloud(center, 88, 12, ticks(1.6f), {.suit = Suit::Venom});
    else ground(center, 88, art, 12, ticks(1.6f));
}

void Combat::shockwave()
{
    deflect(player.position, 230);
    pulse(player.position, 230, Art::Thunder, 40 + player.level, 15);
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
    float radius, const Battle::BattleContactCast& cast, bool returning, bool split)
{
    if (missiles.size() + fragments_.size() >= MissileLimit) return;
    if (expedition.page == Stage::Summit) pierce += 3;
    pierce += build.value(Gear::Rainbow);
    auto& dest = updatingMissiles_ ? fragments_ : missiles;
    dest.push_back({from, aim * (speed / TickRate), art, damage, radius,
        returning ? ReturnFrame * 2 : ticks(1.34f), std::min(pierce, 16), returning, split});
    dest.back().cast = cast;
}

void Combat::shoot(Pointf from, Pointf velocity, int power)
{
    if (missiles.size() < MissileLimit)
        missiles.push_back({from, velocity * (1.f / TickRate), Art::Count, power, 8, ticks(4), 1});
}

void Combat::hazard(Pointf position, float radius, int delay, int power, BattleStatusKind affliction)
{
    // A screen full of burning daggers must leave space for every enemy warning.
    if (fields.size() < FieldLimit + HazardLimit)
        fields.push_back({.position = position, .radius = radius, .life = delay, .duration = delay, .art = Art::Count,
            .damage = power, .hostile = true, .affliction = affliction});
}

void Combat::cloud(Pointf position, float radius, int damage, int duration, const EquipmentLink& item)
{
    if (fields.size() < FieldLimit)
        fields.push_back({.position = position, .radius = radius, .life = duration, .duration = duration,
            .art = Art::Venom, .damage = damage, .emitter = item.source(catalog, player.unit->id, player.unit->team)});
}

void Combat::ground(Pointf position, float radius, Art art, int damage, int duration,
    const Battle::BattleContactCast& cast, bool follows)
{
    if (fields.size() < FieldLimit)
        fields.push_back({position, radius, duration, duration, art, damage, false, follows, cast});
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
    case Art::Fist: return (126.f + 11 * rank) * size * (build.form(art) == Form::First ? 1.4f : 1.f);
    case Art::Blade: return (130.f + 9 * rank) * size * (build.form(art) == Form::First ? 1.3f : 1.f);
    case Art::Stars: return (180.f + 13 * rank) * size;
    case Art::Frost: return (200.f + 13 * rank) * size * (build.evolved(art) ? 1.45f : 1.f)
        * (build.form(art) == Form::First ? .9f : 1.f);
    case Art::Bell: return 260.f * size;
    case Art::Taiji: return (140.f + rank * 10) * size * (build.form(art) == Form::Second ? 1.4f : 1.f);
    case Art::Sun: return 540.f;
    case Art::Blood: return (155.f + rank * 8) * size * (build.form(art) == Form::First ? 1.4f : 1.f);
    default: return 475.f;
    }
}

float Combat::sunCharge() const
{
    const int required = ticks(build.form(Art::Sun) == Form::Second ? .3f : .6f);
    return std::min(1.f, float(still_) / required);
}

BoardPattern Combat::boardPattern() const
{
    const auto path = build.form(Art::Board);
    return {(path == Form::First ? 52.f : 26.f) * build.stats().size, path == Form::Hidden ? 4 : 2};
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
    auto& hero = *player.unit;
    hero.motion.position = player.position;
    target.unit->motion.position = target.position;
    // The hero changes discipline between casts. Sword guard selects sword users.
    if (!hero.actionPlan) hero.actionPlan.emplace();
    hero.actionPlan->normalSkill.magicType = catalog.move(art).MagicType;
    const auto origin = battle.cast(hero, catalog.move(art).ID, target.unit->id);
    for (const auto& change : battle.changes())
    {
        if (change.unitId != hero.id) continue;
        if (change.kind == BattleContactChange::Kind::Protected)
            playerCue(BattleCommonVfx::StatusGuard);
        else if (change.kind == BattleContactChange::Kind::Cleansed)
            playerCue(BattleCommonVfx::CueCleanse);
        else
            playerCue(change.status == BattleStatusKind::SwordGuard ? BattleCommonVfx::CueSword :
                BattleCommonVfx::CuePositive);
    }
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
            launch(from, shot, art, damage, pierce, speed, radius * stats.size, origin,
                (art == Art::Swords && ultimate) || (art == Art::Meridians && hidden), art == Art::Meridians && ultimate);
        }
    };

    switch (art)
    {
    case Art::Fist:
    {
        const float push = first ? 10.f : 5.f;
        if (++punches_ % 3 == 0)
        {
            const bool ninth = expedition.hero == Hero::Wanderer && punches_ % 9 == 0;
            const int power = damage * (ninth ? 3 : 2) + (build.harmonious(art) ? stats.life * 2 / 5 : 0);
            pulse(from, range * (ninth ? 1.72f : 1.28f), art, power, push * 2, origin);
            if (ultimate) pulse(target.position, 112 * stats.size, art, damage, push, origin);
        }
        else
        {
            const float slope = second ? 1.8f : 1.2f;
            show(Visual::Cleave, from, art, range, 12, aim, slope);
            crowd.within(from, range, [&](Enemy& enemy) {
                if (Battle::battleWaveContacts(Battle::BattleAttackForm::Fan, from, aim, 0,
                    range, enemy.radius, enemy.position, slope))
                    strike(enemy, art, damage, push, aim, origin);
            });
        }
        if (hidden) pulse(target.position + aim*82, 127*stats.size, art, damage, 5.f, origin);
        break;
    }
    case Art::Swords:
        fan(2 + count + 2*first, first ? .078f : .115f, 6 + rank, 740, 18);
        if (second)
        {
            aim = -aim;
            fan(3, .22f, 6+rank, 740, 18);
        }
        if (hidden) burst(art, 8, damage, origin);
        break;
    case Art::Blade:
        pulse(from, range, art, damage, first ? 10.f : 5.f, origin);
        if (second) ground(from, range, art, damage*3/5, 14, origin);
        if (hidden) ground(target.position, range, art, damage, 7, origin);
        if (ultimate) ground(from, range, art, damage, 9, origin);
        break;
    case Art::Venom:
    {
        const float radius = (96.f + rank * 8) * stats.size * (first ? 1.4f : 1.f);
        if (build.harmonious(art)) drawIn(second ? from : target.position, radius * 1.6f, art);
        ground(second ? from : target.position, radius, art, damage * (ultimate ? 2 : 1),
            ticks(first ? 1.9f : 2.9f), origin, second);
        if (hidden)
            for (int side : {-1,1})
                ground(target.position + perpendicular(aim)*(radius*side), radius, art, damage, ticks(2), origin);
        if (ultimate) ground(from, radius, art, damage * 2, ticks(2), origin, true);
        break;
    }
    case Art::Meridians:
        fan(3 + count + 3*second, first ? .067f : .24f, 3 + rank + 4*first, 680, 18);
        break;
    case Art::Bell:
        for (int i = 0; i < bellCount() * (ultimate ? 2 : 1); ++i)
            crowd.within(bellPosition(i), 32 * stats.size, [&](Enemy& e) { strike(e, art, damage, 1.2f, {}, origin); });
        break;
    case Art::Frost:
        pulse(from, range, art, damage, 2.8f, origin);
        if (hidden) ground(from + aim*range, range*.76f, art, damage, 23, origin);
        break;
    case Art::Dragon:
    {
        const float slope = tags_.fan.slope * (1 + .12f * count) * stats.size * (second ? 1.6f : 1.f);
        const float push = first ? -6.f : second ? 16.f : 8.f;
        const auto sweep = [&](Pointf start, Pointf forward, int delay) {
            palms.push_back({{start, forward, range, slope, damage, ticks(.5f), -delay}, push, origin});
        };
        sweep(from, aim, 0);
        if (ultimate) sweep(from, aim, ticks(.2f));
        if (hidden)
            for (int side : {-1, 1})
            {
                const auto flank = from + perpendicular(aim) * (84.f * side);
                sweep(flank, direction(target.position - flank), 0);
            }
        break;
    }
    case Art::Stars:
    {
        const int hits = pulse(from, range, art, damage, second ? 7.f : -5.f, origin);
        restore(std::min(first ? 9 : 4, hits));
        if (build.harmonious(art) && hits >= 6 && hero.shield < 8)
        {
            shield(hero, BattleResource::Shield, 8);
            playerCue(BattleCommonVfx::StatusGuard);
        }
        if (hidden) deflect(from, range);
        if (ultimate) ground(from, range, art, damage, 18, origin);
        break;
    }
    case Art::Flames:
    {
        const int shots = 6 + rank + 2 * extra + 4*second;
        for (int i = 0; i < shots; ++i)
            launch(from, polar(Tau * i / shots + frame * .029f), art, damage, first ? 6 : 3,
                first ? 308.f : 440.f, 24 * stats.size, origin);
        if (hidden) ground(from, 141*stats.size, art, damage/2, ticks(2.2f), origin);
        break;
    }
    case Art::Staff:
    {
        Pointf last = from;
        Enemy* next = &target;
        const int steps = (3 + rank + extra + 2*first) * (ultimate ? 2 : 1);
        constexpr int maxBonus = InnerMax + 2 + 1 + 1 + 2 + 2; // Volley, bow, prince, trait, long reach, rain.
        const float reach = (first ? 330.f : 210.f)*stats.size;
        std::array<int, (3 + ArtMax + maxBonus) * 2> seen{};
        assert(steps <= int(seen.size()));
        for (int i = 0; i < steps && next; ++i)
        {
            seen[i] = next->serial;
            strike(*next, art, damage + i * (second ? 6 : 3), 0, next->position-last, origin);
            if (hidden && i%4 == 3) pulse(next->position, 110*stats.size, art, damage, 3.f, origin);
            if (i%3 == 2 && build.harmonious(art)) drawIn(next->position, 160*stats.size, art);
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
        if (ultimate) pulse(last, 118 * stats.size, art, damage, 4.f, origin);
        break;
    }
    case Art::Thunder:
    {
        const float radius = (92.f + 8 * rank) * stats.size * (first ? 1.4f : second ? .8f : 1.f);
        show(Visual::Chain, target.position - Pointf{0, 500}, art, 0, 15, target.position);
        pulse(target.position, radius, art, damage, 3.f, origin);
        if (hidden) ground(from, radius*1.2f, art, damage, 8, origin);
        if (build.harmonious(art)) ground((from + target.position)*.5f, radius, art, damage, 16, origin);
        if (ultimate)
            for (int i : {1, 2}) ground(target.position, radius, art, damage, i * 11, origin);
        break;
    }
    case Art::Taiji:
        pulse(from, range, art, damage, -5, origin);
        ground(from, range, art, damage, ticks(.7f), origin, first);
        break;
    case Art::Sun:
    {
        const bool charged = sunCharge() == 1;
        const auto width = (first ? 30.f : 15.f) * stats.size;
        const auto start = hidden ? from - aim * range : from;
        const auto end = from + aim * range;
        show(Visual::Beam, start, art, width, charged ? 17 : 10, end);
        crowd.within(from, range, [&](Enemy& enemy) {
            if (!Battle::battlePointSegmentWithinRadius(enemy.position, start, end, enemy.radius + width)) return;
            strike(enemy, art, damage * (charged ? 2 : 1), 2, aim, origin);
            if (enemy.strong()) show(Visual::Impact, enemy.position, art, 36, 12);
        });
        if (ultimate && charged)
            for (int i = 1; i <= 3; ++i)
                ground(from + aim * (range * i / 3), 91 * stats.size, art, damage, 7 * i, origin);
        break;
    }
    case Art::Blood:
    {
        constexpr float slope = 1.45f;
        const int wounds = 10 * (stats.life - hero.vitals.hp) / stats.life;
        const int power = damage * (10 + wounds) / 10;
        bool hurt{}, killed{};
        show(Visual::Cleave, from, art, range, 15, aim, slope);
        if (hidden) show(Visual::Cleave, from, art, range, 15, -aim, slope);
        crowd.within(from, range, [&](Enemy& enemy) {
            const auto inArc = [&](Pointf forward) {
                return Battle::battleWaveContacts(Battle::BattleAttackForm::Fan, from, forward, 0,
                    range, enemy.radius, enemy.position, slope);
            };
            if (!inArc(aim) && !(hidden && inArc(-aim))) return;
            const auto& life = enemy.unit->vitals;
            const int before = life.hp;
            const bool finish = second && before * 10 < life.maxHp * 3;
            strike(enemy, art, power * (finish ? 2 : 1), 3, enemy.position - from, origin);
            hurt |= life.hp < before;
            killed |= !enemy.unit->alive;
        });
        if (ultimate && hurt) restore(killed ? 4 : 2);
        if (expedition.hero == Hero::Outcast && hurt && hero.vitals.hp * 2 < stats.life)
            restore(killed ? 3 : 1);
        break;
    }
    case Art::Board:
    {
        const float radius = (150.f + 12 * rank) * stats.size;
        const int delay = ticks(second ? .25f : .5f);
        ground(target.position, radius, art, damage, delay, origin);
        if (ultimate) ground(from, radius, art, damage, delay, origin);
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
    updatingMissiles_ = true;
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
            ground(shot.position, 56, shot.art, shot.damage / 2, ticks(1.2f), shot.cast);
        crowd.within(shot.position, shot.radius, [&](Enemy& enemy) {
            if (!shot.pierce || std::ranges::contains(shot.contacts, enemy.serial)) return;
            shot.contacts[shot.hits++] = enemy.serial;
            --shot.pierce;
            strike(enemy, shot.cast.valid() ? shot.art : Art::Count, shot.damage, 1.f, shot.velocity, shot.cast);
            if (shot.hits == 1 || enemy.strong()) show(Visual::Impact, enemy.position, shot.art, 35, 11);
            if (shot.cast.valid() && shot.art == Art::Meridians && enemy.strong() && build.harmonious(shot.art))
                drawIn(enemy.position, 160 * build.stats().size, shot.art);
            if (shot.art == Art::Flames && shot.hits == 1 && build.harmonious(shot.art))
                ground(enemy.position, 65 * build.stats().size, shot.art, shot.damage/3, ticks(2), shot.cast);
            if (shot.split && shot.hits == 1)
            {
                if (auto* other = crowd.nearest(enemy.position, 360, true))
                {
                    Pointf aim = direction(other->position - shot.position);
                    if (!aim.x && !aim.y) aim = direction(shot.velocity);
                    fragments_.push_back({shot.position, aim * 10, shot.art, shot.damage, shot.radius, 42,
                        3 + 3*(expedition.page == Stage::Summit) + build.value(Gear::Rainbow)});
                    fragments_.back().cast = shot.cast;
                }
            }
        });
        if (!shot.pierce && (!shot.returning || shot.life <= ReturnFrame)) shot.life = 0;
    }
    updatingMissiles_ = false;
    retireMissiles();
    for (const auto& fragment : fragments_)
    {
        if (missiles.size() == MissileLimit) break;
        missiles.push_back(fragment);
    }
    fragments_.clear();
}

void Combat::advanceTaiji(Field& field)
{
    const auto absorbed = deflect(field.position, field.radius);
    field.absorbed = std::min(3, field.absorbed + absorbed);
    if (field.life) return;
    const bool evolved = build.evolved(Art::Taiji);
    const int power = field.damage * (2 + field.absorbed) / 2;
    pulse(field.position, field.radius, Art::Taiji, evolved ? power * 3 / 2 : power, 10, field.cast);
    if (evolved && field.absorbed) restore(field.absorbed * 2);
    if (build.harmonious(Art::Taiji) && field.absorbed && player.held == Counter::Count)
    {
        player.held = Counter::Mirror;
        player.borrowedPower = 6 * field.absorbed;
        playerCue(BattleCommonVfx::StatusMana);
    }
    if (build.form(Art::Taiji) == Form::Hidden)
        crowd.within(field.position, field.radius, [&](Enemy& enemy) {
            immobilize(enemy, player, BattleStatusKind::Stun, ticks(1));
        });
}

void Combat::resolveBoard(const Field& field)
{
    const auto pattern = boardPattern();
    const auto center = field.position;
    std::array<Pointf, 4> arms;
    for (int i = 0; i < pattern.lines; ++i)
    {
        arms[i] = pattern.axis(i) * field.radius;
        show(Visual::Chain, center - arms[i], Art::Board, 0, 16, center + arms[i]);
    }
    if (build.harmonious(Art::Board))
        pulse(center, field.radius * .55f, Art::Board, field.damage, 3, field.cast);
    // A stone at the crossing is captured only once, even with both diagonals.
    crowd.within(center, field.radius, [&](Enemy& enemy) {
        for (int i = 0; i < pattern.lines; ++i)
            if (Battle::battlePointSegmentWithinRadius(enemy.position, center - arms[i], center + arms[i],
                pattern.width + enemy.radius))
            {
                strike(enemy, Art::Board, field.damage, 4, enemy.position - center, field.cast);
                return;
            }
    });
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
                wound(field.damage, Counter::Quake, field.affliction);
            show(Visual::Ring, field.position, Art::Count, field.radius, 22);
        }
        else if (field.art == Art::Taiji) advanceTaiji(field);
        else if (field.art == Art::Board)
        {
            if (!field.life) resolveBoard(field);
        }
        else if (field.art == Art::Venom || field.art == Art::Flames)
        {
            if ((field.duration - field.life) % 18 != 1) continue;
            crowd.within(field.position, field.radius, [&](Enemy& e) {
                strike(e, field.cast.valid() ? field.art : Art::Count, field.damage, 0, {}, field.cast, field.emitter);
            });
        }
        else if (!field.life)
        {
            pulse(field.position, field.radius, field.art, field.damage, 10.f, field.cast);
            if (field.art == Art::Stars)
                deflect(field.position, field.radius);
            if (field.art == Art::Thunder)
                show(Visual::Chain, field.position - Pointf{0, 500}, field.art, 0, 15, field.position);
        }
    }
    std::erase_if(fields, [](const auto& field) { return !field.life; });
}

void Combat::burst(Art art, int count, int damage, const Battle::BattleContactCast& cast)
{
    for (int i = 0; i < count; ++i)
        launch(player.position, polar(i*Tau/count + frame*.07f), art, damage, 4, 510, 22, cast);
}

void Combat::passiveTechniques()
{
    const int power = 20 + player.level;
    if (player.landed)
    {
        reversalUntil_ = frame + ticks(2);
        for (auto art : {Art::Swords, Art::Blade, Art::Frost})
        {
            if (!build.harmonious(art)) continue;
            const auto source = battle.multiHit(*player.unit, catalog.move(art).ID);
            const int damage = build.damage(art, build.rank(art));
            if (art == Art::Swords)
                launch(player.position, -player.heading, art, damage, 8, 740, 32 * build.stats().size, source);
            else pulse(art == Art::Frost ? takeoff_ : player.position, castRange(art), art, damage, 4, source);
        }
        if (build.has(Trait::Flow)) player.cooldown.fill(0);
        if (build.pairing() == Pairing::Rime) freeze(player.position, 174, ticks(1));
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
        burst(Art::Bell, bellCount(), build.damage(Art::Bell, build.rank(Art::Bell)),
            battle.multiHit(*player.unit, catalog.move(Art::Bell).ID));
}

void Combat::pageTechnique()
{
    const int damage = 30 + player.level * 2;
    switch (expedition.page)
    {
    case Stage::Bamboo:
        if (player.landed) pulse(player.position, 165, Art::Swords, damage, 9);
        break;
    case Stage::Peach:
        if (frame % ticks(6) == 0) burst(Art::Meridians, 12, damage);
        break;
    case Stage::Pass:
        if (player.landed) deflect(player.position, 260);
        break;
    case Stage::Temple:
        if (frame % ticks(8) == 0)
        {
            pulse(player.position, 230, Art::Bell, damage, 8);
            crowd.within(player.position, 230, [&](Enemy& e) {
                if (!e.strong()) immobilize(e, player, BattleStatusKind::Stun, ticks(1));
            });
        }
        break;
    case Stage::Sanctum:
        if (player.unit->vitals.hp * 2 < build.stats().life && frame % ticks(3) == 0)
        {
            restore(4);
            pulse(player.position, 185, Art::Flames, damage, 3);
        }
        break;
    default: break; // Other pages modify injury, piercing or mastery directly.
    }
}

void Combat::heroPassive()
{
    switch (expedition.hero)
    {
    case Hero::Fox:
        if (foxTakeoff_)
        {
            foxTakeoff_ = false;
            const float r = 128.f * build.stats().size;
            pulse(takeoff_, r, Art::Blade, 22 + player.level * 2, 4.f,
                battle.multiHit(*player.unit, catalog.move(Art::Blade).ID));
        }
        if (player.landed)
        {
            const float r = 128.f * build.stats().size;
            pulse(player.position, r, Art::Blade, 22 + player.level * 2, 4.f,
                battle.multiHit(*player.unit, catalog.move(Art::Blade).ID));
        }
        break;
    case Hero::Maiden:
        if (!still_) heroCharge_ = std::min(ticks(2), heroCharge_ + 1);
        else if (still_ == 1)
        {
            if (heroCharge_ >= ticks(2))
            {
                freeze(player.position, 195, ticks(.8f), 25 + player.level * 2);
                deflect(player.position, 195);
            }
            heroCharge_ = 0;
        }
        break;
    case Hero::Beggar:
        nearbyEnemies_ = 0;
        crowd.within(player.position, 144.f, [&](Enemy&) { ++nearbyEnemies_; });
        break;
    case Hero::Master:
        if (frame >= heroCooldown_)
        {
            heroCooldown_ = frame + ticks(6);
            if (player.unit->shield < 18)
            {
                shield(*player.unit, BattleResource::Shield, 18);
                playerCue(BattleCommonVfx::StatusGuard);
            }
        }
        break;
    case Hero::Monk:
        if (frame >= heroCooldown_)
        {
            heroCooldown_ = frame + ticks(2);
            const int cleared = deflect(player.position, 155);
            record.wallDeflects += cleared;
            crowd.within(player.position, 155, [&](Enemy& e) {
                if (!e.strong()) immobilize(e, player, BattleStatusKind::ColdPoison, ticks(1.5f));
            });
            show(Visual::Ring, player.position, Art::Sun, 155, 18);
        }
        break;
    case Hero::Invincible:
        if (player.landed)
        {
            const auto before = missiles.size() + fragments_.size();
            burst(Art::Swords, 6, 22 + player.level * 2);
            if (missiles.size() + fragments_.size() > before) ++record.needleDashes;
        }
        break;
    case Hero::Simpleton:
        if (pendingShift_ && frame >= heroCooldown_)
        {
            pendingShift_ = false;
            heroCooldown_ = frame + ticks(1.5f);
            heroToggle_ = !heroToggle_;
            if (heroToggle_) freeze(player.position, 175, ticks(.8f), 28 + player.level * 2);
            else pulse(player.position, 175, Art::Flames, 36 + player.level * 2, 6.f);
        }
        break;
    default: break;
    }
}

void Combat::advance()
{
    advanceBodies();
    if (numberDelay_) --numberDelay_;
    advanceBattleFloatingText(numbers);
    for (auto& effect : effects) --effect.life;
    std::erase_if(effects, [](const auto& effect) { return !effect.life; });
    updateFields();
    advanceWave();
    advancePalms();
    updateMissiles();
    if (!player.unit->alive || player.unit->controlled()) return;
    still_ = lengthSquared(player.position-player.previous) < .001f ? still_+1 : 0;
    heroPassive();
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
        const bool preferStrong = art == Art::Thunder || art == Art::Dragon || art == Art::Sun;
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
        {
            if (auto* next = crowd.nearest(player.position, range, preferStrong))
            {
                cast(art, *next, range);
                ++record.twinProcs;
            }
        }
        if (expedition.hero == Hero::Imp && ++heroCounter_ % 3 == 0)
        {
            if (auto* next = crowd.nearest(player.position, range, preferStrong))
            {
                cast(art, *next, range);
                ++record.twinProcs;
            }
        }
        if (build.has(Trait::Echo) && ++echoCasts_ % 5 == 0) burst(Art::Bell, 8, 20 + player.level);
        delay = build.cooldown(art, rank);
        if (expedition.hero == Hero::Swordsman && frame < heroBuffUntil_) delay = delay * 4 / 5;
        if (art == Art::Blood && build.harmonious(art) && player.unit->vitals.hp * 2 < build.stats().life)
            delay = delay * 10 / 13;
    }
    // Landing and cast effects happen after the missile update. Clear these
    // arrows before drawing their trails or lighting the environment.
    if (deflected_) retireMissiles();
}
} // namespace KysChess::Swarm
