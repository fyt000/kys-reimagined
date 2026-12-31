#include "SwarmCombat.h"
#include "battle/BattleEffectCommandSystem.h"
#include "battle/BattleMath.h"
#include "battle/BattleMovementPhysics.h"
#include "battle/BattleWaveGeometry.h"

#include <cassert>
#include <cmath>
#include <format>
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
constexpr float BellSpeed = .064f;
constexpr int BellRevolution = int(Tau / BellSpeed + .5f);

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

Enemy* Crowd::nearest(Pointf position, float range, bool preferStrong, Pointf aimOffset)
{
    float best{};
    const auto focus = position + aimOffset;
    Enemy* target{};
    for (auto& enemy : enemies)
    {
        if (enemy.unit->vitals.hp <= 0) continue;
        if (lengthSquared(position - enemy.position) > range * range) continue;
        float d2 = lengthSquared(focus - enemy.position);
        if (preferStrong && enemy.strong()) d2 -= range * range;
        if (!target || d2 < best)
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
    battle(Crowd::Capacity + 2, start.seed), links_(std::move(links)),
    equipped_(links_.equipment.size()), tags_(catalog.chess.attackTags())
{
    player.unit = &battle.enter(0, build.stats().life);
    setAppearance(*player.unit, catalog.heroes[id(start.hero)]);
    // These two techniques need contact history, so Combat supplies their effects.
    // Keep their unlocks in the same list used by previews, the Scholar and feats.
    links_.skills.push_back({.name = "凝霜", .art = Art::Frost, .mastery = true,
        .description = "冰封時機隨所選招式而變，詳見冰封千里。"});
    links_.skills.push_back({.name = "照骨", .art = Art::Meridians, .form = Form::First,
        .description = formInfo(Art::Meridians, Form::First).summary});
    bound_.resize(links_.skills.size());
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
    if (expedition.hero == Hero::Outcast && belowPercent(player.unit->vitals.hp, build.stats().life, Balance::LowLife)) return 1.20f;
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

void TowerGate::place(const World& world, Pointf center)
{
    door = center;
    taken = {};
    // Project onto reachable ground first. At a bend several bearings can
    // land on the same point, so spread subsequent keys as far apart as possible.
    std::array<Pointf, 48> spots;
    for (int i = 0; i < int(spots.size()); ++i)
    {
        const auto radial = polar((i+seal.floor)*Tau/24);
        spots[i] = world.arrival(center, center + radial*(i < 24 ? 184 : 118));
        world.resolve(spots[i], Player::Radius, {});
    }
    for (int i = 0; i < int(keys.size()); ++i)
    {
        const auto clearance = [&](Pointf p) {
            float closest = lengthSquared(p-center);
            for (int j = 0; j < i; ++j) closest = std::min(closest, lengthSquared(p-keys[j]));
            if (closest < 4*Touch*Touch) return std::pair{0, closest};
            if (!world.clearView(center, p)) return std::pair{1, closest};
            // The near wall rises about 80 screen pixels over the floor behind it.
            const bool covered = world.wallAt(p, 56) || world.wallAt(p+Pointf{0,106}, 56);
            return std::pair{covered ? 2 : 3, closest};
        };
        keys[i] = *std::ranges::max_element(spots, {}, clearance);
    }
}

void Combat::spawn(Enemy enemy, int hp, Appearance look)
{
    auto& unit = battle.enter(1, hp);
    unit.motion.position = enemy.position;
    setAppearance(unit, look);
    unit.damage.controlImmune = enemy.strong();
    if (enemy.kind == Kind::Boss) enemy.phases = 3;
    if (enemy.kind == Kind::HiddenBoss) enemy.phases = HiddenFights[id(expedition.stage)].phases;
    if (enemy.phases > 1) unit.damage.minimumHp = enemy.phaseFloor(hp);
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

void Combat::show(Visual kind, Pointf from, Art art, float radius, int duration, Pointf to, float slope,
    Battle::BattleAttackForm contact)
{
    if (effects.size() >= EffectLimit) return;
    // A burst can land several blades on the same spot in one step.
    // Keep the first contact there, including its light, until it has opened.
    if (kind == Visual::Impact)
        for (auto it = effects.rbegin(); it != effects.rend() && it->duration - it->life < 5; ++it)
            if (it->kind == kind && it->art == art && lengthSquared(it->position - from) < 32 * 32)
            {
                // A critical hit may already have queued this contact during strike().
                if (it->life == it->duration && contact == Battle::BattleAttackForm::Melee) it->contact = contact;
                return;
            }
    if (kind == Visual::Chain) contact = Battle::BattleAttackForm::Chain;
    effects.push_back({kind, from, to, art, radius, duration, duration, slope, contact});
}

void Combat::restore(int amount)
{
    auto& life = player.unit->vitals;
    life.maxHp = build.stats().life;
    life.hp = std::min(life.hp, life.maxHp);
    const int before = life.hp;
    if (amount > 0)
    {
        battle.heal(*player.unit, amount);
        afterHealing(before, life.hp > before || before == life.maxHp ? amount : 0);
    }
    if (expedition.hero == Hero::Simpleton && life.hp > before && frame >= heroCooldown_) pendingShift_ = true;
}

void Combat::afterHealing(int before, int healed)
{
    auto& hero = *player.unit;
    auto& life = hero.vitals;
    const auto form = build.form(Art::Blood);
    if (form == Form::Second)
        bloodCharge_ = std::min(life.maxHp, bloodCharge_ + healed);
    if (form != Form::First) return;
    bloodOath_ |= belowPercent(before, life.maxHp, Balance::LowLife);
    if (!bloodOath_) return;
    life.hp = std::min(life.hp, std::max(before, percentOf(life.maxHp, Balance::BloodHealCap)));
    const int overflow = healed - (life.hp - before);
    if (overflow <= 0) return;
    const int gain = std::min(overflow, std::max(0, percentOf(life.maxHp, Balance::BloodShieldCap) - bloodShield_));
    hero.shield += gain;
    bloodShield_ += gain;
    bloodExpiry_ = frame + ticks(3);
    player.cues.shieldChanged(hero.shield - gain, hero.shield, frame);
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

void Combat::grantShield(int amount)
{
    auto& hero = *player.unit;
    const int before = hero.shield;
    shield(hero, BattleResource::Shield, amount);
    player.cues.shieldChanged(before, hero.shield, frame);
}

void Combat::refreshDefenses()
{
    auto& hero = *player.unit;
    auto& defense = hero.damage;
    defense.hurtInvincFrames = build.has(Relic::Robe) ? ticks(.58f) : ticks(.36f);
    defense.lethalRecovery.reset();
    if (expedition.hero == Hero::Trickster && frame >= heroCooldown_)
        defense.lethalRecovery = Battle::BattleLethalRecovery{100, std::max(1, build.stats().life / 4), ticks(1.5f)};
    else if (expedition.hero == Hero::Outcast && !heroRevived_)
        defense.lethalRecovery = Battle::BattleLethalRecovery{100, std::max(1, build.stats().life * 3 / 10), ticks(2.f)};
    else if (build.has(Relic::Snow) && !player.revived)
        defense.lethalRecovery = Battle::BattleLethalRecovery{100, percentOf(build.stats().life, Balance::SnowRecovery), ticks(3)};
    const int rank = build.rank(InnerSkill::Tenacity);
    if (rank && (rank > tenacity_ || frame >= nextShield_))
    {
        tenacity_ = rank;
        nextShield_ = frame + ticks(6);
        if (hero.shield < rank * 10) grantShield(rank * 10);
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
    if (player.perfectParry())
    {
        player.guard = 0;
        player.unit->invincible = std::max(player.unit->invincible, ticks(.45f));
        player.guardDelay = percentOf(player.guardDelay, Balance::ParryCooldown);
        player.parryBuffUntil = frame + Player::ParryBuffDuration;
        if (player.held == Counter::Count)
        {
            player.held = source;
            player.borrowedPower = damage;
        }
        crowd.index(player.position);
        deflect(player.position, 210);
        pulse(player.position, 210, Art::Taiji, 42 + player.level * 4, 15.f);
        crowd.within(player.position, 210, [&](Enemy& e) {
            if (!e.strong()) immobilize(e, player, BattleStatusKind::Stun, ticks(1.2f));
        });
        show(Visual::Flash, player.position, Art::Count, 210, 22);
        playerCue(BattleCommonVfx::CueSword);
        feedback.parry = true;
        releaseThunder(true);
        feedback.shake = std::max(feedback.shake, 9.5f);
        feedback.hitstop = std::max(feedback.hitstop, 3);
        return false;
    }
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
                const auto aim = attackDirection(520);
                for (int i : {-1, 0, 1})
                {
                    auto shot = aim;
                    shot.rotate(i * .22f);
                    launch(player.position, shot, Art::Meridians, boltPower, 4, 580, 18 * build.stats().size, {});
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
    const int blocked = damage > 0 ? std::max(1, damage - build.stats().armor) : 0;
    const auto hit = battle.hit(hero, {.cast = cast, .power = blocked,
        .reductionPct = int(std::round(build.stats().protection * 100))});
    for (const auto& change : battle.changes())
    {
        if (change.unitId != hero.id) continue;
        if (change.kind == BattleContactChange::Kind::Applied)
        {
            if (change.status == BattleStatusKind::Poison) record.gotPoisoned = true;
            if (change.status == BattleStatusKind::Bleed) record.gotBleed = true;
        }
        player.cues.contact(change, frame);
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
    bloodShield_ = std::max(0, bloodShield_ - damage.shieldAbsorbed);
    player.cues.shieldChanged(hero.shield + damage.shieldAbsorbed, hero.shield, frame);
    if (damage.shieldAbsorbed && !hero.shield)
    {
        bellShield_ = 0;
        feedback.shieldBreak = true;
        feedback.shake = std::max(feedback.shake, 4.5f);
        if (expedition.hero == Hero::Master) shieldBroke_ = true;
    }
    if (!damage.finalHpDamage && !damage.recoverySucceeded) return false;
    if (build.form(Art::Blood) == Form::First && belowPercent(hero.vitals.hp, hero.vitals.maxHp, Balance::LowLife))
        bloodOath_ = true;
    player.lastWound = frame;
    player.lastHpLoss = damage.recoverySucceeded ? 0 : damage.finalHpDamage;
    feedback.shake = std::max(feedback.shake, 7.f);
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
    if (build.has(Relic::Pill) && frame >= nextPill_ && hero.alive && belowPercent(hero.vitals.hp, hero.vitals.maxHp, Balance::PillThreshold))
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
    if (build.form(Art::Sun) == Form::Hidden) sunOrigin_ = takeoff_;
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

void Combat::guard()
{
    auto& hero = *player.unit;
    player.guard = Player::GuardDuration;
    player.guardDelay = build.stats().guardDelay;
    const int barrier = 18 + build.stats().life / 8;
    if (hero.shield < barrier) shield(hero, BattleResource::Shield, barrier);
    if (build.has(Relic::Robe) && hero.status.statusShield < 90)
        shield(hero, BattleResource::StatusShield, 90);
    deflect(player.position, 115);
    crowd.index(player.position);
    crowd.within(player.position, 105, [&](Enemy& e) {
        if (!e.charging) e.momentum += direction(e.position - player.position) * (e.strong() ? 2.5f : 8.5f);
    });
    dischargeSwords(swords_);
    releaseLotus(petals_);
    if (build.form(Art::Thunder) == Form::Hidden)
    {
        thunderStored_ = powerOf(Art::Thunder);
        player.cooldown[id(Art::Thunder)] = build.cooldown(Art::Thunder, build.rank(Art::Thunder));
    }
    show(Visual::Ring, player.position, Art::Taiji, 115, 16);
    playerCue(BattleCommonVfx::StatusGuard);
    feedback.shake = std::max(feedback.shake, 2.5f);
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
    dischargeSwords(swords_);
    if (taiji_ || moonArrows_) crowd.index(player.position);
    releaseTaiji(forward, true);
    if (moonArrows_ && build.evolved(Art::Stars))
        burst(Art::Stars, std::exchange(moonArrows_, 0), powerOf(Art::Stars), followUp(Art::Stars));
    ++returns;
    ++record.counters;
    record.counterMask |= 1 << id(move);
    feedback.shake = std::max(feedback.shake, 6.5f);
    feedback.hitstop = std::max(feedback.hitstop, 2);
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
        if (enemy.kind == Kind::FengGuard && w.move == Counter::Edge && !fengPatched)
        {
            fengPatched = true;
            playerCue(BattleCommonVfx::CuePositive);
            show(Visual::Flash, enemy.position, Art::Count, 160, 22);
        }
        const bool quake = w.move == Counter::Quake;
        strike(enemy, Art::Count, damage, quake ? 13.f : 4.f, enemy.position - w.origin);
        if (quake) immobilize(enemy, player, BattleStatusKind::Stun, ticks(.8f));
    });
}

void Combat::advancePalms()
{
    std::erase_if(palms, [](const PalmWave& palm) { return palm.age == palm.duration; });
    const auto form = build.form(Art::Dragon);
    std::vector<PalmWave> echoes;
    for (auto& palm : palms)
    {
        if (!palm.sequence) palm.sequence = ++palmSerial_;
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
            else if (form == Form::First && palm.push < 0)
                enemy.sentryUntil = frame + ticks(1.2f);
            else if ((form == Form::Second && !palm.returning) || (form == Form::First && palm.push > 0))
            {
                enemy.launchedBy = palm.sequence;
                enemy.launchUntil = frame + 14;
                enemy.hitChampion = form == Form::First;
            }
            // 震雷驚龍 combo: Dragon Palm waves call down chain sky-lightning on strong or clustered targets.
            if (build.comboActive(Combo::ThunderDragon) && palm.lightningProcs < 2 && (enemy.strong() || palm.contacts.size() % 4 == 1))
            {
                ++palm.lightningProcs;
                const int boltDmg = build.damage(Art::Thunder, build.rank(Art::Thunder)) * 4 / 5;
                show(Visual::Chain, enemy.position - Pointf{0, 480}, Art::Thunder, 0, 15, enemy.position);
                pulse(enemy.position, 96 * build.stats().size, Art::Thunder, boltDmg, 3.f,
                    battle.multiHit(*player.unit, catalog.move(Art::Thunder).ID));
                crowd.within(enemy.position, 96 * build.stats().size, [&](Enemy& hit) {
                    if (!hit.strong()) immobilize(hit, player, BattleStatusKind::Stun, ticks(.55f));
                });
                feedback.combo = true;
                feedback.shake = std::max(feedback.shake, 4.5f);
            }
        });
        if (form == Form::Second && !palm.returning && palm.age == palm.duration && build.evolved(Art::Dragon))
        {
            const auto start = palm.collision.value_or(palm.origin + palm.forward*palm.range);
            PalmWave back{{start,-palm.forward,palm.range,palm.slope,palm.power,palm.duration}, 7.f, palm.cast};
            back.returning = true;
            echoes.push_back(std::move(back));
        }
    }
    for (auto& back : echoes) palms.push_back(std::move(back));
    if (form != Form::First && form != Form::Second) return;
    for (auto& thrown : crowd.enemies)
    {
        if (thrown.launchUntil <= frame || !thrown.unit->alive) continue;
        crowd.within(thrown.position,thrown.radius+5,[&](Enemy& other) {
            if (!thrown.launchUntil || &other == &thrown || (thrown.hitChampion && !other.strong())) return;
            thrown.launchUntil = 0;
            auto p = std::ranges::find(palms,thrown.launchedBy,&PalmWave::sequence);
            if (p != palms.end() && (!p->collision ||
                lengthSquared(*p->collision-p->origin) < lengthSquared(thrown.position-p->origin)))
                p->collision = thrown.position;
            pulse(thrown.position,72*build.stats().size,Art::Dragon,powerOf(Art::Dragon),3,followUp(Art::Dragon));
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

void Combat::contactCues(Enemy& target)
{
    for (const auto& change : battle.changes())
    {
        if (change.unitId == player.unit->id) player.cues.contact(change, frame);
        if (target.strong() && change.unitId == target.unit->id) target.cues.contact(change, frame);
    }
}

bool Combat::strike(Enemy& enemy, Art art, int damage, float push, Pointf incoming, Battle::BattleContactCast cast,
    const std::optional<EffectSourceBinding>& emitter)
{
    if (!enemy.unit->alive || enemy.unit->invincible) return false;
    const auto& stats = build.stats();
    const bool hurt = belowPercent(player.unit->vitals.hp, stats.life, Balance::LowLife);
    const bool fury = hurt && build.has(Trait::Fury);
    float boost = build.has(Relic::Wine) && hurt ? 1.65f : 1.f;
    if (art != Art::Count && enemy.unit->status.has(BattleStatusKind::Poison))
        boost *= 1.f + .25f * build.rank(InnerSkill::Toad);
    if (belowPercent(enemy.unit->vitals.hp, enemy.unit->vitals.maxHp, Balance::LowLife))
        boost *= 1.f + .18f * build.rank(InnerSkill::SacredFire);
    if (frame < reversalUntil_) boost *= 1.f + .20f * build.rank(InnerSkill::Reversal);
    if (frame < player.parryBuffUntil) boost *= 1.25f;
    if (build.has(Trait::Still) && still_ >= TickRate) boost *= 1.42f;
    if (build.has(Trait::Ambush) && enemy.unit->vitals.hp == enemy.unit->vitals.maxHp) boost *= 1.75f;
    if (build.pairing() == Pairing::Venom && enemy.unit->status.has(BattleStatusKind::Poison)) boost *= 1.4f;
    constexpr float closeRange = 4 * 36.f;
    if (build.pairing() == Pairing::Brawl && lengthSquared(enemy.position-player.position) <= closeRange*closeRange)
        boost *= 1.35f;
    if (enemy.chilled())
    {
        boost *= 1.f + .01f*build.value(Gear::Moon);
    }
    if (enemy.strong())
    {
        boost *= 1.f + .6f*build.has(Relic::Drum) + .15f*(expedition.page == Stage::Summit)
            + .01f*build.value(Gear::Pestle) + .45f*build.has(Trait::Duelist);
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
    // A wave and all of its shards share one cast. Only the first contact
    // can spend an existing chill, even when a shard arrives frames later.
    const bool shatter = art == Art::Frost && !secondary_ && build.form(art) == Form::Second
        && std::exchange(enemy.frostCast, cast.provenance().castId) != cast.provenance().castId && enemy.chilled();
    const bool exposed = !secondary_ && art != Art::Meridians && art != Art::Count && enemy.exposedUntil > frame;
    const int beforeHeal = hero.vitals.hp;
    const auto hit = battle.hit(target, {.cast = cast, .power = std::max(1, int(damage * boost * stats.power)),
        .criticalChancePct = exposed ? 100 : stats.critical + 40*fury, .criticalMultiplierPct = critMult, .emitter = emitter});
    contactCues(enemy);
    if (hero.vitals.hp > beforeHeal) afterHealing(beforeHeal, hero.vitals.hp - beforeHeal);
    const auto impact = lengthSquared(incoming) > .001f ? incoming : enemy.position - player.position;
    receive(enemy, art, hit, impact);
    if (hit.criticalMultiplier > 0 && expedition.hero == Hero::Swordmaiden && art != Art::Count
        && random.nextInt(ChessRngStream::BattleSeed, 4) == 0)
    {
        auto aim = direction(enemy.position - player.position);
        if (!aim.x && !aim.y) aim = player.heading;
        launch(player.position, aim, Art::Swords, std::max(12, damage * 2 / 3), 5, 820, 16 * stats.size, {});
    }
    const bool crit = hit.criticalMultiplier > 0;
    if (hit.result.blocked()) return false;
    if (exposed) enemy.exposedUntil = 0;
    if (art == Art::Meridians && build.form(art) == Form::First && target.alive)
    {
        enemy.exposedUntil = frame + ticks(1.5f);
        enemy.cues.trigger(BattleCommonVfx::StatusApplied, frame);
    }
    if (target.alive && !enemy.strong() && art != Art::Count && build.harmonious(art))
    {
        if (art == Art::Dragon) immobilize(enemy, player, BattleStatusKind::Stun, ticks(.5f));
        if (art == Art::Bell || art == Art::Sun)
            immobilize(enemy, player, BattleStatusKind::Ice, ticks(art == Art::Bell ? .5f : 1.f));
    }
    if (push && !enemy.charging)
        enemy.momentum += direction(impact) * (push * (enemy.strong() ? .15f : 1.f));
    if (!secondary_ && art != Art::Count && hit.result.finalHpDamage > 0)
        formContact(enemy, art, crit);
    if (shatter)
    {
        target.status.clear(BattleStatusKind::ColdPoison);
        target.status.clear(BattleStatusKind::Ice);
        secondary_ = true;
        pulse(enemy.position, 72 * stats.size, art, damage, 2, battle.singleHit(hero));
        if (build.evolved(art))
            if (auto* core = ground(enemy.position,90*stats.size,art,0,18,cast))
                core->effect = GroundEffect::IceCore;
        secondary_ = false;
    }
    return crit;
}

void Combat::receive(Enemy& enemy, Art art, const Battle::BattleContactDamage& hit, Pointf impact)
{
    const auto& damage = hit.result;
    auto& target = *enemy.unit;
    enemy.cues.shieldChanged(target.shield + damage.shieldAbsorbed, target.shield, frame);
    if (damage.shieldAbsorbed && !target.shield) feedback.shieldBreak = true;
    if (!damage.finalHpDamage) return;
    if (hit.criticalMultiplier > 0)
    {
        ++record.crits;
        feedback.crit = true;
        feedback.shake = std::max(feedback.shake, enemy.strong() ? 4.8f : 2.8f);
    }
    if (art != Art::Count)
    {
        player.damage[id(art)] += damage.finalHpDamage;
        if (feedback.hitArt == Art::Count || hit.criticalMultiplier > 0) feedback.hitArt = art;
    }
    const bool poison = damage.damageKind == BattleDamageKind::Poison;
    if (damage.killed)
    {
        if (host_ == enemy.serial) hostPosition_ = enemy.position;
        enemy.finalDamage = damage.finalHpDamage;
        enemy.impact = impact;
        enemy.diedPoisoned = poison || art == Art::Venom || target.status.has(BattleStatusKind::Poison);
        feedback.kill = true;
        if (enemy.strong())
        {
            feedback.strongKill = true;
            feedback.shake = std::max(feedback.shake, enemy.kind == Kind::Boss ? 12.f : 8.5f);
            feedback.hitstop = std::max(feedback.hitstop, enemy.kind == Kind::Boss ? 4 : 3);
        }
        if (enemy.kind == Kind::Boss)
            record.halfHpBossKill = belowPercent(player.unit->vitals.hp, build.stats().life, Balance::LowLife);
    }
    else if (target.damage.minimumHp && target.vitals.hp == target.damage.minimumHp)
    {
        ++enemy.phase;
        target.damage.minimumHp = enemy.phaseFloor(target.vitals.maxHp);
        target.invincible = ticks(2.8f);
        if (enemy.kind == Kind::HiddenBoss)
        {
            enemy.winding = enemy.charging = 0;
            target.invincible = ticks(1.6f);
            if (expedition.stage == Stage::Sanctum)
            {
                target.invincible = ticks(.6f);
                const auto seal = std::ranges::find(TowerSeals, enemy.phase+1, &TowerSeal::floor);
                if (seal != TowerSeals.end())
                {
                    tower.emplace(*seal);
                    tower->place(world, player.position);
                }
            }
        }
        enemy.cooldown = 1;
        show(Visual::Flash, enemy.position, Art::Count, 180, 36);
        feedback.shake = std::max(feedback.shake, 10.f);
        feedback.hitstop = std::max(feedback.hitstop, 3);
    }
    const bool tick = poison || damage.damageKind == BattleDamageKind::Bleed;
    if (tick && enemy.strong()) enemy.cues.trigger(BattleCommonVfx::StatusTick, frame);
    if (!tick && (hit.criticalMultiplier > 0 || enemy.strong()))
        show(Visual::Impact, enemy.position, art, hit.criticalMultiplier ? 44.f : 34.f, 11);
    enemy.flash = tick ? 3 : 8;

    // Spend the crowd budget on new targets. Hits on a visible target can
    // still merge. Serial numbers outlive the battle roster's recycled slots.
    const bool pending = std::ranges::contains(numbers, enemy.serial, &BattleTextEffect::FollowUnitId);
    if (!pending && !enemy.strong() && !hit.criticalMultiplier && numberDelay_) return;
    const Color ink = hit.criticalMultiplier ? Color{255, 214, 108, 255} : Color{238, 233, 218, 255};
    addBattleDamageNumber(numbers, {enemy.serial, enemy.position, target.vitals.maxHp, damage.finalHpDamage,
        hit.criticalMultiplier, hit.criticalMultiplier ? 27 : 21, ink}, BattleDamageTextStyle::Compact);
    if (!pending) numberDelay_ = 2;
}

void Combat::beginStep()
{
    feedback = {};
    refreshDefenses();
    // Expiry has no contact event. Compare the hero's marks across the status tick only.
    const auto before = snapshotBattleStatusVfx(*player.unit);
    const auto hits = battle.advance();
    if (player.unit->alive) player.cues.transition(before, snapshotBattleStatusVfx(*player.unit), frame);
    if (hits.empty()) return;
    // The crowd is compacted after drops. Rebuild the ID lookup only on frames
    // with periodic damage, before any retaliation can enqueue fresh contacts.
    for (auto& enemy : crowd.enemies) targets_[enemy.unit->id] = &enemy;
    bool wounded{};
    std::vector<Enemy*> ignitions;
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
        if (hit.result.damageKind == BattleDamageKind::Poison && enemy.fireSeed > frame) ignitions.push_back(&enemy);
    }
    if (!ignitions.empty())
    {
        crowd.index(player.position);
        secondary_ = true;
        for (auto* e : ignitions) if (e->fireSeed) ignite(*e);
        secondary_ = false;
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

Missile* Combat::launch(Pointf from, Pointf aim, Art art, int damage, int pierce, float speed,
    float radius, const Battle::BattleContactCast& cast, bool returning, bool split,
    float accel, float maxSpeed, float curve, int bounces)
{
    if (missiles.size() + fragments_.size() >= MissileLimit) return nullptr;
    if (expedition.page == Stage::Summit) pierce += 3;
    pierce += build.value(Gear::Rainbow);
    auto& dest = updatingMissiles_ ? fragments_ : missiles;
    Missile shot{from, aim * (speed / TickRate), art, damage, radius,
        returning ? ReturnFrame * 2 : ticks(1.42f), std::min(pierce, 16), returning, split};
    shot.cast = cast;
    shot.accel = accel;
    shot.maxSpeed = maxSpeed;
    shot.curve = curve;
    shot.bounces = bounces;
    dest.push_back(shot);
    return &dest.back();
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

Field* Combat::ground(Pointf position, float radius, Art art, int damage, int duration,
    const Battle::BattleContactCast& cast, bool follows)
{
    if (fields.size() >= FieldLimit) return nullptr;
    fields.push_back({position, radius, duration, duration, art, damage, false, follows, cast});
    return &fields.back();
}

int Combat::bellCount() const
{
    const int rank = build.rank(Art::Bell);
    if (!rank) return 0;
    return 2 + (rank + 1) / 2 + build.stats().bonus;
}

Pointf Combat::bellPosition(int i, FrameSample sample) const
{
    const int n = bellCount();
    const bool outer = i >= n;
    const float angle = (outer ? -1.f : 1.f) * sample.tick(frame) * BellSpeed + float(i % n) * Tau / n;
    const auto form = build.form(Art::Bell);
    const auto other = std::span(bellAway_).subspan(outer ? 0 : n, n);
    const bool tighten = form == Form::Hidden && std::ranges::any_of(other, [&](int until) { return until > frame; });
    const float scale = form == Form::First ? .72f : form == Form::Second ? 1.34f : tighten ? .56f : 1.f;
    return sample.position(player) + polar(angle) * ((outer ? 142.f : 85.f) * build.stats().size * scale);
}

float Combat::castRange(Art art) const
{
    // A short-range art must be able to reach its target before spending its full cooldown.
    const int rank = build.rank(art);
    const float size = build.stats().size;
    switch (art)
    {
    case Art::Fist: return (126.f + 11 * rank) * size;
    case Art::Blade: return (130.f + 9 * rank) * size;
    case Art::Stars: return (180.f + 13 * rank) * size;
    case Art::Frost: return (200.f + 13 * rank) * size;
    case Art::Bell: return 260.f * size;
    case Art::Taiji: return (140.f + rank * 10) * size;
    case Art::Sun: return 540.f;
    case Art::Blood: return (155.f + rank * 8) * size;
    default: return 475.f;
    }
}

float Combat::sunCharge() const
{
    const auto form = build.form(Art::Sun);
    if (form == Form::First) return sunReady_ ? 1.f : sunHits_ / 3.f;
    if (form == Form::Hidden) return sunOrigin_ ? 1.f : 0.f;
    const int required = ticks(form == Form::Second ? .5f : .6f);
    return std::min(1.f, float(still_) / required);
}

BoardPattern Combat::boardPattern() const
{
    return {26.f * build.stats().size, 2};
}

Combat::Cast Combat::followUp(Art art)
{
    return battle.multiHit(*player.unit, catalog.move(art).ID);
}

int Combat::powerOf(Art art) const
{
    return build.damage(art, build.rank(art));
}

void Combat::lineStrike(Pointf a, Pointf b, float width, Art art, int power, const Cast& cast)
{
    show(Visual::Beam, a, art, width, 14, b);
    crowd.within((a + b) * .5f, (b - a).norm() * .5f + width, [&](Enemy& enemy) {
        if (Battle::battlePointSegmentWithinRadius(enemy.position, a, b, enemy.radius + width))
            strike(enemy, art, power, 0, b - a, cast);
    });
}

void Combat::formContact(Enemy& enemy, Art art, bool critical)
{
    secondary_ = true;
    if (critical)
    {
        if (staffCharge_)
        {
            const int force = std::exchange(staffCharge_, 0) * powerOf(Art::Staff) / 2;
            pulse(enemy.position, 145 * build.stats().size, Art::Staff, force, 6, followUp(Art::Staff));
            if (build.evolved(Art::Staff))
                lineStrike(enemy.position, player.position, 40, Art::Staff, force / 2, followUp(Art::Staff));
        }
        if (art != Art::Board && build.form(Art::Board) == Form::Second) triggerBoard();
    }
    if (host_ == enemy.serial && enemy.unit->alive && ++hostHits_ == 3)
    {
        hostHits_ = 0;
        Enemy* victim = &enemy;
        float nearest = 300 * 300;
        crowd.within(enemy.position, 300, [&](Enemy& e) {
            const float d = lengthSquared(e.position - enemy.position);
            if (&e != &enemy && d < nearest)
            {
                victim = &e;
                nearest = d;
            }
        });
        show(Visual::Chain, enemy.position, Art::Venom, 0, 12, victim->position);
        show(Visual::Ring, victim->position, Art::Venom, 55, 12);
        strike(*victim, Art::Venom, powerOf(Art::Venom) * 2, 0, {}, followUp(Art::Venom));
    }
    if (art == Art::Flames && enemy.fireSeed > frame) ignite(enemy);
    secondary_ = false;
}

void Combat::ignite(Enemy& enemy)
{
    enemy.fireSeed = 0;
    const int damage = powerOf(Art::Flames);
    const auto cast = followUp(Art::Flames);
    pulse(enemy.position, 96 * build.stats().size, Art::Flames, damage * 2, 2, cast);
    if (build.evolved(Art::Flames))
        if (auto* f = ground(enemy.position, 80, Art::Flames, damage / 3, ticks(1.5f), cast))
            f->effect = GroundEffect::Embers;
}

void Combat::poisonPulse(Enemy& enemy, bool detonate)
{
    auto& unit = *enemy.unit;
    auto* poison = unit.status.find(BattleStatusKind::Poison);
    if (!poison || unit.invincible) return;
    const int amount = detonate ? Battle::remainingPoisonDamage(unit)
                                : std::max(1, unit.vitals.hp * Battle::poisonDamagePercent(poison->behavior) / 100);
    if (detonate) unit.status.clear(BattleStatusKind::Poison);
    if (amount > 0)
        receive(enemy, Art::Venom, battle.hit(unit, {.cast = battle.singleHit(*player.unit), .power = amount}),
                enemy.position - player.position);
    if (enemy.fireSeed > frame) ignite(enemy);
}

void Combat::bleedTick(Enemy& enemy, bool detonate)
{
    auto& unit = *enemy.unit;
    auto* bleed = unit.status.find(BattleStatusKind::Bleed);
    if (!bleed || unit.invincible) return;
    const int amount = Battle::previewBleedDamage(unit, detonate ? bleed->remainingFrames
                                                                 : bleed->behavior->rules.front().intervalFrames);
    if (detonate) unit.status.clear(BattleStatusKind::Bleed);
    if (amount > 0)
        receive(enemy, Art::Blade, battle.hit(unit, {.cast = battle.singleHit(*player.unit), .power = amount}),
                enemy.position - player.position);
}

void Combat::castBlade(Pointf from, Pointf aim, float range, const Cast& cast)
{
    constexpr Art art = Art::Blade;
    const auto form = build.form(art);
    const bool ultimate = build.evolved(art);
    const bool vortex = build.comboActive(Combo::BladeStars);
    if (vortex) drawIn(from, range * 1.4f, Art::Stars);
    int bleedHits{}, stacks{};
    const int damage = powerOf(art);
    crowd.within(from, range, [&](Enemy& e) {
        auto* bleed = e.unit->status.find(BattleStatusKind::Bleed);
        if (bleed) ++bleedHits;
        const auto delta = e.position - from;
        const bool edge = lengthSquared(delta) >= range * range * .48f;
        if (form == Form::Hidden && delta.x * aim.x + delta.y * aim.y < 0) return;
        if (bleed && ((edge && form == Form::First) || form == Form::Second)) bleedTick(e, form == Form::First);
        const bool light = (form == Form::First && !edge) || form == Form::Second;
        strike(e, art, light ? damage * 2 / 3 : damage, form == Form::Second ? 0 : 5, delta, cast);
        if (form == Form::Second && ultimate)
            if (auto* current = e.unit->status.find(BattleStatusKind::Bleed))
                stacks = std::max(stacks, current->stacks);
    });
    feedback.shake = std::max(feedback.shake, 2.6f);
    if (vortex && bleedHits)
    {
        auto& hero = *player.unit;
        const int cap = 24 + build.rank(art) * 4;
        if (hero.shield < cap) grantShield(std::min(cap, hero.shield + bleedHits * 2));
        feedback.combo = true;
    }
    if (form == Form::Hidden)
    {
        show(Visual::Cleave, from, art, range, 12, aim, 2);
        pulse(previousBlade_.value_or(from), range, art, damage, 3, cast);
        if (dashBlade_)
        {
            pulse(*dashBlade_, range, art, damage, 3, cast);
            dashBlade_.reset();
        }
        previousBlade_ = from;
        return;
    }
    show(Visual::Ring, from, art, range, 16);
    if (form == Form::First) show(Visual::Ring, from, art, range * .69f, 16);
    if (ultimate)
    {
        if (auto* f = ground(from, range, art, damage, 10, followUp(art))) f->sequence = stacks;
    }
}

void Combat::castVenom(Enemy& target, Pointf aim, const Cast& cast)
{
    constexpr Art art = Art::Venom;
    const auto form = build.form(art);
    const auto from = player.position;
    const int damage = powerOf(art);
    const float radius = (96.f + build.rank(art) * 8) * build.stats().size;
    auto spot = lengthSquared(manualAim) > .001f ? from + aim * 210.f : target.position;
    if (form == Form::Hidden)
    {
        auto host = std::ranges::find(crowd.enemies, host_, &Enemy::serial);
        if (host == crowd.enemies.end() || !host->unit->alive || lengthSquared(host->position - from) > 560 * 560)
        {
            host_ = target.serial;
            hostPosition_ = target.position;
            hostHits_ = 0;
        }
        auto& victim = host_ == target.serial ? target : *host;
        if (build.harmonious(art)) drawIn(victim.position, radius * 1.6f, art);
        show(Visual::Chain, from, art, 0, 14, victim.position);
        strike(victim, art, damage * 2, 0, aim, cast);
        return;
    }
    if (form == Form::Second) spot = from;
    if (form == Form::First || form == Form::Second)
    {
        const auto effect = form == Form::First ? GroundEffect::PoisonPool : GroundEffect::PoisonAura;
        auto found = std::ranges::find(fields, effect, &Field::effect);
        if (found != fields.end())
        {
            if (form == Form::First)
            {
                bool occupied{};
                crowd.within(found->position, found->radius, [&](Enemy&) { occupied = true; });
                if (occupied)
                    spot = found->position;
                else
                    poisonCycle_ = 0;
            }
            fields.erase(found);
        }
        else
            poisonCycle_ = 0;
        if (form == Form::First && ++poisonCycle_ == 3)
        {
            poisonCycle_ = 0;
            const auto reach = build.evolved(art) ? radius * 1.5f : radius;
            if (build.evolved(art)) drawIn(spot, reach, art);
            crowd.within(spot, reach, [&](Enemy& e) { poisonPulse(e, true); });
            show(Visual::Flash, spot, art, radius, 18);
        }
        if (build.harmonious(art)) drawIn(spot, radius * 1.6f, art);
        if (auto* f = ground(spot, radius, art, damage, ticks(3), cast, form == Form::Second)) f->effect = effect;
        if (form == Form::First) show(Visual::Chain, from, art, 0, 15, spot);
        return;
    }
    if (build.harmonious(art)) drawIn(spot, radius * 1.6f, art);
    const float dist = std::clamp((spot - from).norm(), 48.f, 360.f);
    if (auto* orb = launch(from, aim, art, damage, 1, 520, 16 * build.stats().size, cast))
    {
        orb->life = std::max(3, ticks(dist / 520.f));
        orb->lob = true;
        orb->payloadRadius = radius;
        orb->payloadDuration = ticks(2.9f);
    }
    else
        ground(spot, radius, art, damage, ticks(2.9f), cast);
}

Pointf Combat::attackDirection(float range)
{
    if (lengthSquared(manualAim) > .001f) return direction(manualAim);
    const auto* target = crowd.nearest(player.position, range);
    if (target && lengthSquared(target->position - player.position) > .001f)
        return direction(target->position - player.position);
    return player.heading;
}

void Combat::dischargeSwords(int count)
{
    if (!count) return;
    swords_ -= count;
    const auto aim = attackDirection(580);
    const auto cast = followUp(Art::Swords);
    const bool back = build.evolved(Art::Swords);
    for (int i = 0; i < count; ++i)
    {
        const auto start = player.position + polar(Tau * i / count) * 50;
        const auto dir = direction(player.position + aim * 210 - start);
        if (auto* shot = launch(start, dir, Art::Swords, powerOf(Art::Swords), 10, 740, 20, cast, back))
            shot->flight = Flight::StoredSword;
    }
}

void Combat::castSwords(Enemy& target, Pointf aim, const Cast& cast)
{
    constexpr Art art = Art::Swords;
    const auto from = player.position;
    const auto form = build.form(art);
    const int rank = build.rank(art);
    const int n = 2 + (rank - 1) / 2 + build.stats().bonus;
    const int damage = powerOf(art);
    const float size = build.stats().size;
    const bool back = build.evolved(art);
    const auto fan = [&](Pointf start, Pointf dir, int count, int side, Pointf home) {
        for (int i = 0; i < count; ++i)
        {
            auto ray = dir;
            ray.rotate((i - (count - 1) * .5f) * .12f);
            auto* s = launch(start, ray, art, damage, 6 + rank, 480, 18 * size, cast, back, false, 16.f / TickRate,
                             780.f / TickRate);
            if (!s || !side) continue;
            s->flight = Flight::CrossSword;
            s->group = swordVolley_;
            s->extra = side;
            s->home = home;
            s->fixedHome = true;
        }
    };
    if (form == Form::First)
    {
        if (auto* s = launch(from, aim, art, damage * 2, 12, 660, 32 * size, cast, back))
        {
            s->flight = Flight::GreatSword;
            s->extra = std::min(n - 1, 6);
            s->life = ReturnFrame * 2;
        }
    }
    else if (form == Form::Second)
    {
        ++swordVolley_;
        const auto shadow = shadow_.value_or(from - perpendicular(aim) * 72);
        const auto to = lengthSquared(manualAim) > .001f ? from + aim * 240 : target.position;
        auto other = direction(to - shadow);
        if (!other.x && !other.y) other = aim;
        show(Visual::Ring, shadow, art, 32, 16);
        fan(from, aim, (n + 1) / 2, 1, shadow);
        fan(shadow, other, n / 2, 2, from);
        shadow_ = from;
    }
    else if (form == Form::Hidden)
    {
        fan(from, aim, 1, 0, {});
        if (swords_ + n - 1 > 8) dischargeSwords(1);
        swords_ = std::min(8, swords_ + n - 1);
    }
    else
        fan(from, aim, n, 0, {});
}

void Combat::castMeridians(Pointf aim, const Cast& cast)
{
    constexpr Art art = Art::Meridians;
    const int rank = build.rank(art);
    const int n = 3 + (rank - 1) / 2 + build.stats().bonus;
    const auto form = build.form(art);
    const bool evolved = build.evolved(art);
    const auto from = player.position;
    const float radius = 18 * build.stats().size;
    const auto hits = form == Form::Second ? std::make_shared<VolleyHits>() : nullptr;
    std::array<int, 16> assigned{};
    ++volley_;
    for (int i = 0; i < n + (form == Form::First && evolved); ++i)
    {
        auto dir = aim;
        dir.rotate((i - (n - 1) * .5f) * (form == Form::First ? .045f : .24f));
        if (form == Form::Second || i == n)
        {
            float best = 480.f * 480;
            crowd.within(from, 480, [&](Enemy& e) {
                if (i == n && (!e.strong() || e.exposedUntil > frame || e.unit->status.has(BattleStatusKind::Exposed)))
                    return;
                if (std::ranges::contains(assigned, e.serial)) return;
                const auto delta = e.position - from;
                const float d = lengthSquared(delta);
                if (d <= .001f || d >= best) return;
                best = d;
                dir = direction(delta);
                assigned[i] = e.serial;
            });
        }
        auto* s = launch(from, dir, art, powerOf(art), 3 + rank, 560, radius, cast, form == Form::Hidden,
                         evolved && form == Form::Second, 0, 0, 0, form == Form::None ? 1 : 0);
        if (!s) break;
        s->volley = hits;
        if (form == Form::Hidden)
        {
            s->flight = Flight::Outward;
            s->group = volley_;
        }
    }
}

void Combat::castBell(const Cast& cast)
{
    constexpr Art art = Art::Bell;
    const int n = bellCount();
    const auto form = build.form(art);
    const bool evolved = build.evolved(art);
    const auto from = player.position;
    const float size = build.stats().size;
    if (!player.unit->shield)
        bellShield_ = 0;
    else if (!bellShield_)
        bellShield_ = frame + 1;
    if (!nextBell_) nextBell_ = frame + BellRevolution;
    const auto detach = [&](int i, Pointf pos) {
        if (auto* s = launch(pos, direction(pos - from), art, powerOf(art), 6, 490, 20 * size, cast, true))
        {
            s->flight = Flight::LooseBell;
            s->extra = i;
            bellAway_[i] = frame + s->life;
            nextBell_ = frame + BellRevolution;
        }
    };
    const int total = n * (evolved ? 2 : 1);
    for (int i = 0; i < total; ++i)
    {
        if (looseBell(i)) continue;
        const auto pos = bellPosition(i);
        const auto out = direction(pos - from);
        bool release{};
        crowd.within(pos, 32 * size, [&](Enemy& e) {
            const auto tangent = perpendicular(out) * (i < n ? 1.f : -1.f);
            strike(e, art, powerOf(art), form == Form::Second ? 6 : 1.2f, form == Form::Second ? tangent : Pointf{},
                   cast);
            if (form == Form::First && bellShield_ && e.bellShield != bellShield_)
            {
                e.bellShield = bellShield_;
                pulse(pos, 68 * size, art, powerOf(art), 2, cast);
            }
            if (form == Form::Second && e.lastBell != i)
            {
                e.lastBell = i;
                e.bellRings |= i < n ? 1 : 2;
                if (i >= n && !e.strong()) e.momentum += out * -9;
                if (++e.bellHits == 3 || (e.strong() && e.bellRings == 3))
                {
                    e.bellHits = e.bellRings = 0;
                    launch(pos, out, art, powerOf(art) * 2, 5, 550, 22 * size, cast);
                }
            }
            if (!e.unit->status.has(BattleStatusKind::Bleed)) return;
            release = form == Form::Hidden;
            if (build.comboActive(Combo::BellBlade) && frame >= bellBladeCooldown_)
            {
                bellBladeCooldown_ = frame + 18;
                launch(pos, out, Art::Blade, powerOf(Art::Blade) * 3 / 4, 4, 420, 20 * size, followUp(Art::Blade),
                       false, false, .038f);
                feedback.combo = true;
            }
        });
        if (release || (form == Form::Hidden && frame >= nextBell_)) detach(i, pos);
    }
}

void Combat::releaseLotus(int layers)
{
    if (!layers) return;
    petals_ -= layers;
    const auto cast = followUp(Art::Flames);
    const int n = (6 + build.stats().bonus) * layers;
    for (int i = 0; i < n; ++i)
        if (auto* s = launch(player.position, polar(Tau * i / n), Art::Flames, powerOf(Art::Flames) * 2, 5, 460,
                             25 * build.stats().size, cast))
            s->flight = Flight::Petal;
}

void Combat::castFlames(Pointf aim, const Cast& cast)
{
    constexpr Art art = Art::Flames;
    const auto form = build.form(art);
    if (form == Form::Hidden)
    {
        if (petals_ == 3) releaseLotus(1);
        ++petals_;
        pulse(player.position, 105 * build.stats().size, art, powerOf(art) / 2, 0, cast);
        return;
    }
    const float size = build.stats().size;
    const int damage = powerOf(art);
    const int shots = 6 + build.rank(art) + 2 * build.stats().bonus;
    if (form == Form::First)
    {
        for (int side : {-1, 1})
        {
            auto ray = aim;
            ray.rotate(side * .48f);
            if (auto* s = launch(player.position, ray, art, damage * 2, 16, 480, 28 * size, cast, false, false,
                                 -side * .032f))
            {
                s->flight = Flight::FireArc;
                s->home = player.position;
                s->extra = side;
            }
        }
        return;
    }
    for (int i = 0; i < shots; ++i)
        if (auto* s = launch(player.position, polar(Tau * i / shots + frame * .029f), art, damage, 3, Balance::FlameSpeed, 24 * size,
                             cast, false, false, (i % 2 ? 1.f : -1.f) * .032f))
            if (form == Form::Second) s->pierce = 1;
}

void Combat::castStaff(Enemy& target, const Cast& cast)
{
    constexpr Art art = Art::Staff;
    const auto form = build.form(art);
    const auto size = build.stats().size;
    const bool evolved = build.evolved(art);
    const int damage = powerOf(art);
    const int budget = 3 + build.rank(art) + build.stats().bonus;
    const int steps = form == Form::Hidden ? 3 :
        evolved && form != Form::Second ? percentOf(budget, 100 + Balance::StaffExtraSteps) : budget;
    const float reach = (form == Form::First ? 330.f : 210.f) * size;
    std::array<Enemy*, 40> path{};
    assert(steps <= int(path.size()));
    auto last = player.position;
    auto* next = &target;
    int count{};
    while (count < steps && next)
    {
        const int i = count++;
        path[i] = next;
        const auto pos = next->position;
        show(Visual::Chain, last, art, 0, 13, pos);
        strike(*next, art, damage + i * 3, 0, pos - last, cast);
        if (count % 3 == 0 && build.harmonious(art)) drawIn(pos, 160 * size, art);
        last = pos;
        if (count == steps) break;
        if (form == Form::Second && count >= 2)
        {
            next = path[count % 2];
            if (!next->unit->alive) next = nullptr;
        }
        else
        {
            next = nullptr;
            float best = form == Form::First ? -1.f : reach * reach;
            crowd.within(last, reach, [&](Enemy& e) {
                if (std::ranges::contains(std::span(path).first(count), &e)) return;
                const auto d = lengthSquared(e.position - last);
                if (form == Form::First ? d > best : d < best)
                {
                    next = &e;
                    best = d;
                }
            });
        }
        if (!next && form == Form::Second)
        {
            auto& survivor = *path[i];
            strike(survivor, art, damage * std::min(6, steps - count), 3, {}, cast);
        }
    }
    if (form == Form::First && count >= 3)
    {
        for (int i = count - 2; i >= 0; --i)
        {
            auto& e = *path[i];
            show(Visual::Chain, last, art, 0, 22, e.position);
            strike(e, art, damage, 2, e.position - last, cast);
            last = e.position;
        }
        if (evolved) pulse(path[count - 1]->position, 115 * size, art, damage, 4, cast);
    }
    if (form == Form::Hidden) staffCharge_ = std::min(6, staffCharge_ + budget - count);
    if (evolved && form == Form::Second && count > 1)
        lineStrike(path[0]->position, path[1]->position, 36 * size, art, damage, cast);
    else if (evolved && form != Form::Hidden)
        pulse(last, 122 * size, art, damage, 5, cast);
    if (build.comboActive(Combo::StaffFist))
    {
        pulse(last, 104 * size, Art::Fist, damage, 5, followUp(Art::Fist));
        feedback.combo = true;
    }
}

void Combat::releaseThunder(bool perfect)
{
    if (!thunderStored_) return;
    const int damage = std::exchange(thunderStored_, 0);
    const auto from = player.position;
    const float radius = 115 * build.stats().size;
    const auto cast = followUp(Art::Thunder);
    if (build.evolved(Art::Thunder))
        for (int i : {1, 2})
        {
            if (perfect)
                pulse(from, radius * (1 + i * .4f), Art::Thunder, damage, 4, cast);
            else
                ground(from, radius * (1 + i * .4f), Art::Thunder, damage, i * 10, cast);
        }
    pulse(from, radius, Art::Thunder, damage * 2, 5, cast);
}

void Combat::castThunder(Enemy& target, const Cast& cast)
{
    constexpr Art art = Art::Thunder;
    const auto form = build.form(art);
    const bool evolved = build.evolved(art);
    const float radius = (92.f + 8 * build.rank(art)) * build.stats().size;
    const auto end = form == Form::Hidden ? player.position : target.position;
    const int damage = powerOf(art);
    if (form == Form::Hidden && player.guard)
    {
        thunderStored_ = damage;
        return;
    }
    if (form == Form::First)
    {
        std::array<Enemy*, 12> touched{};
        std::array<Enemy*, 3> ends{};
        int count{};
        for (int i = 0; i < (evolved ? 3 : 1); ++i)
        {
            auto* victim = &target;
            if (i && !target.strong())
            {
                float nearest = castRange(art) * castRange(art);
                crowd.within(player.position, castRange(art), [&](Enemy& e) {
                    const auto d = lengthSquared(e.position - player.position);
                    if (d >= nearest || std::ranges::contains(ends, &e)) return;
                    nearest = d;
                    victim = &e;
                });
            }
            ends[i] = victim;
            auto start = victim->position;
            int hops{};
            for (; hops < 4; ++hops)
            {
                Enemy* next{};
                float best{};
                crowd.within(start, radius * 1.65f, [&](Enemy& e) {
                    if (e.strong() || &e == victim || std::ranges::contains(touched, &e)) return;
                    const float d = lengthSquared(e.position - victim->position);
                    if (d > best)
                    {
                        next = &e;
                        best = d;
                    }
                });
                if (!next) break;
                touched[count++] = next;
                start = next->position;
            }
            show(Visual::Chain, start - Pointf{0, 500}, art, 0, 15, start);
            for (int j = count - 1; j >= count - hops; --j)
            {
                auto& e = *touched[j];
                show(Visual::Chain, start, art, 0, 16, e.position);
                strike(e, art, damage, 1, e.position - start, cast);
                start = e.position;
            }
            if (hops) show(Visual::Chain, start, art, 0, 16, victim->position);
            strike(*victim, art, damage + damage * hops / 2, 2, {}, cast);
        }
    }
    else if (form == Form::Second)
    {
        for (int i = 0; i < (evolved ? 3 : 1); ++i)
            if (auto* f = ground(end, radius, art, damage, 1 + i * 11, cast))
            {
                f->effect = GroundEffect::Spark;
                f->sequence = target.serial;
                f->absorbed = evolved ? 1 : 2;
            }
    }
    else
    {
        show(Visual::Chain, end - Pointf{0, 500}, art, 0, 15, end);
        pulse(end, radius, art, damage, 3, cast);
    }
    if (build.harmonious(art)) ground((player.position + target.position) * .5f, radius, art, damage, 16, cast);
    feedback.shake = std::max(feedback.shake, 3.6f);
}

void Combat::onLanding()
{
    const auto end = player.position;
    const auto dashHit = [&](Enemy& e, float radius) {
        return Battle::battlePointSegmentWithinRadius(e.position, takeoff_, end, radius + e.radius);
    };
    if (build.form(Art::Blade) == Form::Hidden)
    {
        const auto cast = followUp(Art::Blade);
        if (build.evolved(Art::Blade))
        {
            dashBlade_ = takeoff_;
            previousBlade_ = end;
        }
        crowd.within(end, (end - takeoff_).norm() + 48, [&](Enemy& e) {
            if (e.unit->status.has(BattleStatusKind::Bleed) && dashHit(e, 48))
                strike(e, Art::Blade, powerOf(Art::Blade), 3, end - takeoff_, cast);
        });
        show(Visual::Chain, takeoff_, Art::Blade, 0, 14, end);
    }
    if (build.form(Art::Blood) == Form::Hidden)
    {
        const auto cast = followUp(Art::Blood);
        int taken{};
        crowd.within(end, (end - takeoff_).norm() + 55, [&](Enemy& e) {
            if (e.bloodMark <= frame || !dashHit(e, 55)) return;
            e.bloodMark = 0;
            ++taken;
            const bool bleeding = e.unit->status.has(BattleStatusKind::Bleed);
            const int damage = powerOf(Art::Blood);
            strike(e, Art::Blood, damage * 2, 4, takeoff_ - end, cast);
            if (bleeding) strike(e, Art::Blood, damage, 3, takeoff_ - end, cast);
        });
        if (taken)
        {
            show(Visual::Cleave, end, Art::Blood, castRange(Art::Blood), 16, -player.heading, 1.5f);
            if (build.evolved(Art::Blood)) restore(2 + 2 * std::min(3, taken));
        }
    }
}

void Combat::releaseTaiji(Pointf aim, bool counter)
{
    if (!taiji_) return;
    const auto stored = *taiji_;
    taiji_.reset();
    const auto from = player.position;
    if (counter && build.evolved(Art::Taiji))
    {
        const auto end = from + aim * (stored.radius * 2);
        lineStrike(from, end, stored.radius * .55f, Art::Taiji, stored.damage, stored.cast);
        crowd.within(from, stored.radius * 2.6f, [&](Enemy& e) {
            if (!e.strong()
                && Battle::battlePointSegmentWithinRadius(e.position, from, end, e.radius + stored.radius * .55f))
                immobilize(e, player, BattleStatusKind::Stun, ticks(1));
        });
    }
    else
        pulse(from, stored.radius, Art::Taiji, stored.damage, 10, stored.cast);
}

void Combat::advanceForms()
{
    const auto from = player.position;
    if (player.landed) onLanding();
    if (!player.guard || !player.unit->shield) releaseThunder(false);
    if (bloodShield_ && frame >= bloodExpiry_)
    {
        auto& value = player.unit->shield;
        value = std::max(0, value - std::exchange(bloodShield_, 0));
    }
    if (host_)
    {
        auto it = std::ranges::find(crowd.enemies, host_, &Enemy::serial);
        if (it != crowd.enemies.end() && it->unit->alive)
        {
            hostPosition_ = it->position;
            if (frame % 10 == 0) show(Visual::Ring, it->position, Art::Venom, it->radius + 12, 12);
        }
        else if (!build.evolved(Art::Venom))
            host_ = hostHits_ = 0;
        else if (auto* next = crowd.nearest(hostPosition_, 475, true))
        {
            show(Visual::Chain, hostPosition_, Art::Venom, 0, 14, next->position);
            host_ = next->serial;
            hostPosition_ = next->position;
        }
        else
            host_ = hostHits_ = 0;
    }
    if (build.form(Art::Venom) == Form::Second)
    {
        if (!poisonTrail_) poisonTrail_ = player.previous;
        poisonTravel_ += (from - player.previous).norm();
        if (poisonTravel_ >= 144)
        {
            poisonTravel_ = std::fmod(poisonTravel_, 144.f);
            const float radius = (96.f + build.rank(Art::Venom) * 8) * build.stats().size;
            crowd.within(from, radius, [&](Enemy& e) { poisonPulse(e, false); });
            show(Visual::Ring, from, Art::Venom, radius, 14);
            if (build.evolved(Art::Venom))
            {
                const auto cast = followUp(Art::Venom);
                for (int i : {0, 1})
                    ground(*poisonTrail_ + (from - *poisonTrail_) * (.5f * i), radius * .55f, Art::Venom,
                           powerOf(Art::Venom) / 2, ticks(2), cast);
            }
            poisonTrail_ = from;
        }
    }
    if (build.form(Art::Flames) == Form::First && frame % 15 == 0)
    {
        const auto cast = followUp(Art::Flames);
        for (auto& e : crowd.enemies)
            if (e.burning > frame && e.unit->alive && lengthSquared(e.position - e.previous) > .01f)
                crowd.within(e.position, 65, [&](Enemy& other) {
                    if (&e != &other) strike(other, Art::Flames, powerOf(Art::Flames) / 2, 0, {}, cast);
                });
    }
    if (build.form(Art::Frost) == Form::First)
        for (auto& e : crowd.enemies)
        {
            if (!e.frostExit || e.frostPatch == frame || !e.unit->alive) continue;
            e.frostExit = false;
            if (!e.chilled()) continue;
            const auto cast = followUp(Art::Frost);
            crowd.within(e.position, 95, [&](Enemy& other) {
                if (!other.chilled()) strike(other, Art::Frost, powerOf(Art::Frost) / 2, 0, {}, cast);
            });
        }
    if (build.form(Art::Stars) == Form::Second)
        for (auto& e : crowd.enemies)
            if (e.pullUntil == frame && e.unit->alive) immobilize(e, player, BattleStatusKind::Stun, ticks(.5f));
    if (build.form(Art::Bell) == Form::First && build.evolved(Art::Bell) && frame >= nextBellShield_)
        for (auto& shot : missiles)
        {
            if (shot.art != Art::Count || !shot.life) continue;
            const int n = bellCount();
            bool stopped{};
            for (int i = n; i < n * 2; ++i)
            {
                if (lengthSquared(shot.position - bellPosition(i)) > 38 * 38) continue;
                shot.life = 0;
                deflected_ = stopped = true;
                nextBellShield_ = frame + BellRevolution;
                auto& hero = *player.unit;
                grantShield(std::min(36, hero.shield + 6));
                show(Visual::Impact, shot.position, Art::Bell, 34, 10);
                break;
            }
            if (stopped) break;
        }
    if (stones_) advanceBoard();
}

void Combat::castSun(Pointf aim, float range, const Cast& cast)
{
    constexpr Art art = Art::Sun;
    const auto form = build.form(art);
    const bool charged = sunCharge() == 1;
    const auto from = player.position;
    const auto start = sunOrigin_.value_or(from);
    sunOrigin_.reset();
    if (lengthSquared(from - start) > .001f) aim = direction(from - start);
    const auto end = from + aim * range;
    const auto& stats = build.stats();
    auto& hero = *player.unit;
    const float width = 15 * stats.size;
    const int damage = powerOf(art);
    show(Visual::Beam, start, art, width, charged ? 17 : 10, end);
    if (charged) feedback.shake = std::max(feedback.shake, 4.f);
    std::array<Pointf, 3> points{};
    int hits{}, strong{};
    Pointf anchor = end;
    crowd.within(from, range + (start - from).norm(), [&](Enemy& enemy) {
        if (!Battle::battlePointSegmentWithinRadius(enemy.position, start, end, enemy.radius + width)) return;
        // Crowd buckets are spatial, not ordered along the beam.
        auto spot = enemy.position;
        const auto distance = [&](Pointf p) { return lengthSquared(p - start); };
        for (int i = 0; i < std::min(hits, 3); ++i)
            if (distance(spot) < distance(points[i])) std::swap(spot, points[i]);
        if (hits < 3) points[hits] = spot;
        ++hits;
        if (enemy.strong() && (!strong || distance(enemy.position) < distance(anchor)))
        {
            strong = enemy.serial;
            anchor = enemy.position;
        }
        strike(enemy, art, damage * (charged ? 2 : 1), 2, aim, cast);
    });
    if (form == Form::First)
    {
        sunHits_ = strong ? (strong == sunTarget_ ? sunHits_ + 1 : 1) : 0;
        sunTarget_ = strong;
        sunReady_ = hits >= 3 || sunHits_ >= 3;
        if (sunReady_) sunHits_ = 0;
    }
    // 烈陽貫脈 combo: charged Sun Finger launches 4 flanking Meridian bolts along the beam.
    if (charged && build.comboActive(Combo::SunMeridian))
    {
        const int boltDmg = build.damage(Art::Meridians, build.rank(Art::Meridians));
        const auto mCast = battle.multiHit(hero, catalog.move(Art::Meridians).ID);
        for (float side : {-1.f, 1.f})
            for (int step : {1, 2})
            {
                auto dir = aim;
                dir.rotate(side * (.35f + .22f * step));
                launch(from + aim * (range * .25f * step), dir, Art::Meridians, boltDmg, 5, 580, 18 * stats.size, mCast,
                       false, false, 0, 0, 0, 1);
            }
        feedback.combo = true;
    }
    if (!charged || !build.evolved(art)) return;
    if (form == Form::Second)
        for (auto& mark : fields)
            if (mark.effect == GroundEffect::SunMark && mark.life)
            {
                mark.life = 0;
                if (Battle::battlePointSegmentWithinRadius(mark.position, start, end, width + 24))
                    pulse(mark.position, mark.radius, art, mark.damage, 2, cast);
            }
    for (int i = 0; i < 3; ++i)
    {
        auto spot = from + aim * (range * (i + 1) / 3);
        if (form == Form::First)
        {
            if (i >= hits && !strong) break;
            spot = i < hits ? points[i] : anchor;
        }
        if (form == Form::Hidden) spot = i == 0 ? start : i == 1 ? from : end;
        ground(spot, 91 * stats.size, art, damage, 7 * (i + 1), cast);
        if (form == Form::Second)
            if (auto* mark = ground(spot, 65 * stats.size, art, damage, ticks(3), cast))
                mark->effect = GroundEffect::SunMark;
    }
}

void Combat::castBlood(Pointf aim, float range, const Cast& cast)
{
    constexpr Art art = Art::Blood;
    const auto form = build.form(art);
    const auto& stats = build.stats();
    const auto from = player.position;
    auto& hero = *player.unit;
    auto& hp = hero.vitals.hp;
    if (form == Form::First)
    {
        // Round the retained life up so paying the cost never crosses the floor.
        const int floor = stats.life - percentOf(stats.life, 100 - Balance::BloodLifeFloor);
        hp -= std::min(percentOf(stats.life, Balance::BloodCost), std::max(0, hp - floor));
        bloodOath_ |= belowPercent(hp, stats.life, Balance::LowLife);
    }
    const int wounds = form == Form::Second ? 0 : 100 * (stats.life - hp) / (stats.life * Balance::BloodLifeStep);
    const int damage = percentOf(powerOf(art), 100 + wounds * Balance::BloodDamageStep);
    const int charge = bloodCharge_;
    bool hurt{}, killed{}, bledHit{}, spent{};
    show(Visual::Cleave, from, art, range, 15, aim, 1.45f);
    crowd.within(from, range, [&](Enemy& enemy) {
        if (!Battle::battleWaveContacts(Battle::BattleAttackForm::Fan, from, aim, 0, range, enemy.radius,
                                        enemy.position, 1.45f))
            return;
        const auto& life = enemy.unit->vitals;
        const int before = life.hp;
        bledHit |= enemy.unit->status.has(BattleStatusKind::Bleed);
        const bool finish = charge && belowPercent(life.hp, life.maxHp, Balance::LowLife);
        if (form == Form::Hidden) enemy.bloodMark = frame + ticks(4);
        const int base = form == Form::Hidden ? damage * 2 / 3 : damage;
        strike(enemy, art, base + (finish ? charge * 2 : 0), 3, enemy.position - from, cast);
        spent |= finish && life.hp < before;
        hurt |= life.hp < before;
        killed |= !enemy.unit->alive && (form != Form::Second || finish);
    });
    if (spent) bloodCharge_ = build.evolved(art) && killed ? percentOf(charge, Balance::BloodRefund) : 0;
    feedback.shake = std::max(feedback.shake, 3.f);
    // 血劍修羅 combo: Blood Blade fires 3 crimson sword waves forward and shields on bleeding hits.
    if (build.comboActive(Combo::BloodSword))
    {
        const int swordDmg = build.damage(Art::Swords, build.rank(Art::Swords)) * 4 / 5;
        const auto sCast = battle.multiHit(hero, catalog.move(Art::Swords).ID);
        for (int i : {-1, 0, 1})
        {
            auto dir = aim;
            dir.rotate(i * .18f);
            launch(from, dir, Art::Swords, swordDmg, 5, 480, 18 * stats.size, sCast, false, false, 14.f / TickRate,
                   760.f / TickRate);
        }
        if (bledHit)
        {
            const int cap = 20 + build.rank(art) * 4;
            if (hero.shield < cap) grantShield(std::min(cap, hero.shield + 4));
        }
        feedback.combo = true;
    }
    if (build.evolved(art) && hurt && form == Form::First) restore(killed ? 4 : 2);
    if (expedition.hero == Hero::Outcast && hurt && belowPercent(hp, stats.life, Balance::LowLife))
        restore(killed ? 3 : 1);
}

std::string Combat::formMeter(Art art) const
{
    const auto form = build.form(art);
    if (form == Form::None) return {};
    switch (art)
    {
    case Art::Fist: return std::format("{}/3", punches_ % 3 + 1);
    case Art::Swords:
        if (form == Form::Hidden) return std::format("{}/8", swords_);
        break;
    case Art::Venom:
        if (form == Form::First) return std::format("{}/3", poisonCycle_);
        if (form == Form::Hidden) return std::format("{}/3", hostHits_);
        return std::format("{}丈", int(poisonTravel_ / 36));
    case Art::Staff:
        if (form == Form::Hidden) return std::format("{}/6", staffCharge_);
        break;
    case Art::Stars:
        if (form == Form::Hidden) return std::format("{}", moonArrows_);
        break;
    case Art::Flames:
        if (form == Form::Hidden) return std::format("{}/3", petals_);
        break;
    case Art::Thunder:
        if (thunderStored_) return "蓄雷";
        break;
    case Art::Taiji:
        if (taiji_) return "蓄勁";
        break;
    case Art::Blood:
        if (form == Form::First && bloodOath_) return "血契";
        if (form == Form::Second) return std::format("{}", bloodCharge_);
        break;
    case Art::Board:
        if (form == Form::First) return std::format("{}/3", stones_);
        break;
    default: break;
    }
    return {};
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
    contactCues(target);
    const Pointf from = player.position;
    const bool directional = art == Art::Fist || art == Art::Swords || art == Art::Meridians || art == Art::Frost
                             || (art == Art::Flames && first) || art == Art::Dragon || art == Art::Sun
                             || art == Art::Blood || art == Art::Venom;
    Pointf aim =
        directional && lengthSquared(manualAim) > .001f ? direction(manualAim) : direction(target.position - from);
    if (!aim.x && !aim.y) aim = player.heading;
    if (art != Art::Bell)
    {
        player.facing = aim;
        player.lastCast = frame;
        player.casting = art;
    }
    switch (art)
    {
    case Art::Fist:
    {
        const float push = second ? 0.f : 5.f;
        if (++punches_ % 3 == 0)
        {
            const bool ninth = expedition.hero == Hero::Wanderer && punches_ % 9 == 0;
            const int power = damage * (ninth ? 3 : 2) + (build.harmonious(art) ? percentOf(stats.life, Balance::FistLifeBonus) : 0);
            const auto radius = range * (ninth ? 1.72f : 1.28f);
            if (first)
            {
                const auto end = target.position + aim * radius;
                if (!target.strong()) target.momentum += aim * 22;
                lineStrike(from, end, 42 * stats.size, art, power, origin);
                if (ultimate) lineStrike(end, from, 42 * stats.size, art, damage, origin);
            }
            else if (hidden && fistTargets_[0] && fistTargets_[1])
            {
                auto marks = fistMarks_;
                for (const auto& enemy : crowd.enemies)
                    for (int i : {0, 1})
                        if (enemy.serial == fistTargets_[i]) marks[i] = enemy.position;
                lineStrike(marks[0], marks[1], radius * .5f, art, power, origin);
                if (fistTargets_[0] == fistTargets_[1]) pulse(marks[0], radius * .5f, art, power, 0, origin);
                if (ultimate) lineStrike((marks[0] + marks[1]) * .5f, from, 65 * stats.size, art, damage, origin);
            }
            else
            {
                pulse(from, radius, art, power, push * 2, origin);
                const int spent = second ? percentOf(hero.shield, Balance::FistShieldCost) : 0;
                if (spent)
                {
                    hero.shield -= spent;
                    int contacts{};
                    bool strongHit{};
                    crowd.within(from, radius, [&](Enemy& e) {
                        const int hp = e.unit->vitals.hp;
                        strike(e, art, damage + spent * 4, 0, {}, origin);
                        if (e.unit->vitals.hp == hp) return;
                        ++contacts;
                        strongHit |= e.strong();
                    });
                    show(Visual::Ring, from, art, radius, 28);
                    if (ultimate && (contacts >= 3 || strongHit))
                        hero.shield += spent;
                    else
                        bloodShield_ = std::max(0, bloodShield_ - spent);
                }
            }
            feedback.shake = std::max(feedback.shake, ninth ? 6.f : 3.2f);

            // 借勢打穴 combo: 3rd Fist shockwave radiates 3 bouncing Staff strikes outward.
            if (build.comboActive(Combo::StaffFist))
            {
                const int staffDmg = build.damage(Art::Staff, build.rank(Art::Staff)) * 4 / 5;
                const auto staffCast = battle.multiHit(hero, catalog.move(Art::Staff).ID);
                Pointf prev = target.position;
                std::array<int, 3> hitIds{};
                int n{};
                crowd.within(from, 250 * stats.size, [&](Enemy& e) {
                    if (n >= 3) return;
                    hitIds[n++] = e.serial;
                    strike(e, Art::Staff, staffDmg, 2.f, e.position - prev, staffCast);
                    show(Visual::Chain, prev, Art::Staff, 0, 13, e.position);
                    prev = e.position;
                });
                if (n) feedback.combo = true;
            }
        }
        else
        {
            if (hidden)
            {
                const auto index = (punches_ - 1) % 3;
                fistMarks_[index] = target.position;
                fistTargets_[index] = target.serial;
                show(Visual::Ring, target.position, art, 40, 28);
            }
            const float slope = 1.2f;
            show(Visual::Cleave, from, art, range, 12, aim, slope);
            crowd.within(from, range, [&](Enemy& enemy) {
                if (Battle::battleWaveContacts(Battle::BattleAttackForm::Fan, from, aim, 0, range, enemy.radius,
                                               enemy.position, slope))
                {
                    strike(enemy, art, damage, push, aim, origin);
                    show(Visual::Impact, enemy.position, art, 30, 10, {}, 0, Battle::BattleAttackForm::Melee);
                }
            });
        }
        break;
    }
    case Art::Swords:
        castSwords(target, aim, origin);
        // 劍上霜 combo: Casting Swords emits a visible Frost-Sword Slowing Aura around the player.
        if (build.comboActive(Combo::FrostSword))
        {
            const float aura = 168.f * stats.size;
            const int frostDmg = std::max(8, build.damage(Art::Frost, build.rank(Art::Frost)) / 2);
            const auto frostCast = battle.multiHit(hero, catalog.move(Art::Frost).ID);
            crowd.within(from, aura, [&](Enemy& e) {
                immobilize(e, player, BattleStatusKind::ColdPoison, ticks(1.6f));
                strike(e, Art::Frost, frostDmg, 2.5f, e.position - from, frostCast);
            });
            show(Visual::Ring, from, Art::Frost, aura, 22);
            feedback.combo = true;
        }
        break;
    case Art::Blade: castBlade(from, aim, range, origin); break;
    case Art::Venom: castVenom(target, aim, origin); break;
    case Art::Meridians: castMeridians(aim, origin); break;
    case Art::Bell: castBell(origin); break;
    case Art::Frost:
    {
        if (first && ultimate)
            crowd.within(from, range, [&](Enemy& e) {
                if (e.frostExit && e.chilled()) immobilize(e, player, BattleStatusKind::Ice, ticks(.72f));
            });
        if (!hidden) pulse(from, range, art, damage, 2.8f, origin);
        if (first)
        {
            if (auto* ice = ground(from, range, art, damage, ticks(2.5f), origin)) ice->effect = GroundEffect::Frost;
            break;
        }
        const int shards = 4 + (rank >= 4);
        const auto volley = hidden ? std::make_shared<VolleyHits>() : nullptr;
        for (int i = 0; i < shards; ++i)
        {
            auto dir = aim;
            dir.rotate((i - (shards - 1) * .5f) * .22f);
            if (auto* s = launch(from, dir, art, damage * 3 / 4, 2 + rank / 2, 500, 15 * stats.size, origin))
                if (hidden)
                {
                    s->flight = Flight::FrostShard;
                    s->volley = volley;
                    ++volley->flying;
                    s->life = ticks(.72f);
                }
        }
        break;
    }
    case Art::Dragon:
    {
        const float slope = tags_.fan.slope * (1 + .12f * count) * stats.size;
        const auto sweep = [&](Pointf start, Pointf forward, float distance, int delay, float push) {
            palms.push_back({{start, forward, distance, slope, damage, ticks(.5f), -delay}, push, origin});
        };
        if (hidden)
        {
            const auto cross = target.position;
            for (int side : {-1, 1})
            {
                const auto flank = perpendicular(aim) * float(side);
                sweep(cross + flank * range, -flank, range, 0, 4);
                if (ultimate) sweep(cross + aim * (side * range), aim * float(-side), range, 14, 4);
            }
            ground(cross, range * .45f, art, damage * 2, ticks(.5f), origin);
            if (ultimate) ground(cross, range * .45f, art, damage * 2, ticks(.5f) + 14, origin);
        }
        else
        {
            sweep(from, aim, range, 0, first ? -13.f : second ? 15.f : 8.f);
            if (ultimate && first) sweep(from, aim, range, ticks(.36f), 16);
        }
        feedback.shake = std::max(feedback.shake, 3.2f);
        break;
    }
    case Art::Stars:
    {
        const int hits = pulse(from, range, art, damage, second ? 12.f : -5.f, origin);
        if (second)
        {
            crowd.within(from, range, [&](Enemy& e) {
                if (e.strong())
                    ground(e.position, 85 * stats.size, art, damage, 12, origin);
                else
                {
                    const auto away = direction(e.position - from);
                    e.momentum = away * std::max(0.f, (range - (e.position - from).norm()) * .21f);
                    e.pullUntil = frame + 13;
                }
            });
            if (ultimate) ground(from, range, art, damage, 18, origin);
        }
        else if (hidden)
        {
            const int arrows = deflect(from, range);
            restore(arrows * 2);
            moonArrows_ = std::min(12, moonArrows_ + arrows + hits / 3);
            if (moonArrows_ >= 3 && player.held == Counter::Count)
            {
                player.held = Counter::Mirror;
                player.borrowedPower = moonArrows_ * 4;
                if (!ultimate) moonArrows_ -= 3;
            }
        }
        else
        {
            const int health = hero.vitals.hp;
            const int amount = std::min(first ? 9 : 4, hits);
            restore(amount);
            if (first)
            {
                const int surplus = std::max(0, health + amount - stats.life);
                grantShield(std::min(percentOf(stats.life, Balance::StarsShieldCap), hero.shield + surplus));
                if (ultimate && hero.shield) pulse(from, range, art, damage, -7, origin);
            }
        }
        if (build.harmonious(art) && hits >= 6 && hero.shield < 8) grantShield(8);
        break;
    }
    case Art::Flames: castFlames(aim, origin); break;
    case Art::Staff: castStaff(target, origin); break;
    case Art::Thunder: castThunder(target, origin); break;
    case Art::Taiji:
        pulse(from, range, art, damage, -5, origin);
        ground(from, range, art, damage, ticks(.7f), origin, first);
        break;
    case Art::Sun: castSun(aim, range, origin); break;
    case Art::Blood: castBlood(aim, range, origin); break;
    case Art::Board: placeStone(target.position, origin); break;
    case Art::Count: std::unreachable();
    }
}

bool Combat::flightContact(Missile& shot, Enemy& enemy)
{
    const bool outbound = shot.life > ReturnFrame;
    const bool marked = shot.flight == Flight::Outward;
    if (marked && outbound)
    {
        enemy.meridianMark = shot.group;
        show(Visual::Ring, enemy.position, shot.art, 27, 16);
        return false;
    }
    const bool prior = secondary_;
    secondary_ |= shot.flight == Flight::Needle;
    const bool seeded = enemy.fireSeed > frame;
    const bool crit =
        strike(enemy, shot.cast.valid() ? shot.art : Art::Count, shot.damage, 1.f, shot.velocity, shot.cast);
    secondary_ = prior;
    if (shot.flight == Flight::GreatSword && (!shot.returning || outbound))
    {
        if (enemy.strong() && shot.extra)
        {
            for (int i = 0; i < shot.extra; ++i) strike(enemy, shot.art, shot.damage / 2, 0, shot.velocity, shot.cast);
            shot.extra = 0;
        }
    }
    if (shot.flight == Flight::CrossSword && enemy.unit->alive)
    {
        if (enemy.swordVolley != shot.group)
        {
            enemy.swordVolley = shot.group;
            enemy.swordSide = 0;
        }
        const int sides = enemy.swordSide | shot.extra;
        if (enemy.swordSide != 3 && sides == 3) immobilize(enemy, player, BattleStatusKind::Exposed, ticks(1.5f));
        enemy.swordSide = sides;
    }
    if (shot.art == Art::Meridians && shot.volley)
    {
        auto& hits = shot.volley->targets;
        if (!std::ranges::contains(hits, enemy.serial))
        {
            hits.push_back(enemy.serial);
            if (hits.size() >= 2 && hits.size() <= 4)
            {
                const auto first = std::ranges::find(crowd.enemies, hits.front(), &Enemy::serial);
                if (first != crowd.enemies.end())
                {
                    show(Visual::Chain, enemy.position, shot.art, 0, 15, first->position);
                    strike(*first, shot.art, shot.damage, 0, {}, shot.cast);
                }
            }
        }
    }
    if (marked && enemy.meridianMark == shot.group)
    {
        enemy.meridianMark = 0;
        auto* far = &enemy;
        if (build.evolved(shot.art))
        {
            float longest{};
            crowd.within(shot.position, 480, [&](Enemy& e) {
                const float d = lengthSquared(e.position - shot.position);
                if (e.meridianMark == shot.group && d > longest)
                {
                    longest = d;
                    far = &e;
                }
            });
        }
        const auto ray = far == &enemy ? direction(shot.velocity) : direction(far->position - shot.position);
        for (int side : {-1, 1})
        {
            auto dir = ray;
            dir.rotate(side * .23f);
            if (auto* part = launch(shot.position, dir, shot.art, shot.damage, 3, 540, shot.radius, shot.cast))
                if (build.evolved(shot.art)) part->targetSerial = far->serial;
        }
    }
    if (shot.flight == Flight::FrostShard && crit && !shot.volley->flower) bloom(shot, enemy.position);
    if (shot.art == Art::Flames && shot.cast.valid() && build.form(shot.art) == Form::Second && !seeded)
        enemy.fireSeed = frame + ticks(4);
    return true;
}

void Combat::finishGreatSword(Missile& shot)
{
    if (!shot.hits) return;
    const auto chase = [&](int serial) {
        auto e = std::ranges::find(crowd.enemies, serial, &Enemy::serial);
        if (e == crowd.enemies.end() || !e->unit->alive) return;
        show(Visual::Impact, e->position, shot.art, 38, 12);
        strike(*e, shot.art, shot.damage / 2, 0, {}, shot.cast);
    };
    for (int i = 0; i < shot.extra; ++i) chase(shot.contacts.front());
    if (shot.returning)
        for (int i = shot.hits - 1; i >= 0; --i) chase(shot.contacts[i]);
}

void Combat::bloom(const Missile& shot, Pointf center)
{
    shot.volley->flower = true;
    const float r = castRange(Art::Frost) * .65f;
    pulse(center, r, shot.art, shot.damage * 2, 2, shot.cast);
    if (!build.evolved(shot.art)) return;
    freeze(center, r * .6f, ticks(.7f));
    if (auto* f = ground(center, r * 1.5f, shot.art, shot.damage * 2, 18, shot.cast)) f->effect = GroundEffect::Flower;
}

void Combat::finishFlight(Missile& shot)
{
    if (shot.flight == Flight::GreatSword && !shot.returning) finishGreatSword(shot);
    if (shot.flight == Flight::FrostShard && --shot.volley->flying == 0 && !shot.volley->flower)
        bloom(shot, shot.position);
    if (shot.flight == Flight::StoredSword && shot.returning) swordGuards_ = std::min(8, swordGuards_ + 1);
    if (shot.flight == Flight::LooseBell)
    {
        bellAway_[shot.extra] = 0;
        if (build.evolved(Art::Bell))
            launch(player.position, -direction(shot.velocity), Art::Bell, shot.damage, 4, 520, 25, shot.cast);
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
            if (shot.flight == Flight::GreatSword) finishGreatSword(shot);
            shot.contacts = {};
            shot.hits = 0;
            shot.pierce = 16;
        }
        if (shot.returning && shot.life <= ReturnFrame)
        {
            const auto delta = (shot.fixedHome ? shot.home : player.position) - shot.position;
            if (lengthSquared(delta) < 16 * 16)
            {
                shot.life = 0;
                finishFlight(shot);
                continue;
            }
            shot.velocity = direction(delta) * 14.f;
        }
        else
        {
            if (shot.targetSerial)
            {
                const Enemy* locked{};
                crowd.within(shot.position, 420.f, [&](const Enemy& candidate) {
                    if (candidate.serial == shot.targetSerial && candidate.unit->alive
                        && !std::ranges::contains(std::span(shot.contacts).first(shot.hits), candidate.serial))
                        locked = &candidate;
                });
                if (locked)
                {
                    const auto desired = direction(locked->position - shot.position);
                    const float speed = shot.velocity.norm();
                    if ((desired.x || desired.y) && speed > .001f)
                    {
                        const float diff = std::remainder(
                            std::atan2(desired.y, desired.x) - std::atan2(shot.velocity.y, shot.velocity.x), Tau);
                        shot.velocity.rotate(std::clamp(diff, -.18f, .18f));
                    }
                }
                else
                    shot.targetSerial = 0;
            }
            if (shot.curve) shot.velocity.rotate(shot.curve);
            if (shot.accel && shot.maxSpeed > 0)
            {
                const float speed = shot.velocity.norm();
                if (speed > .001f && speed < shot.maxSpeed)
                    shot.velocity *= std::min(shot.maxSpeed, speed + shot.accel) / speed;
            }
        }
        shot.distanceBeforeStep += (shot.position - shot.previous).norm();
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
            if (swordGuards_ && lengthSquared(shot.position - player.position) < 72 * 72)
            {
                --swordGuards_;
                show(Visual::Impact, shot.position, Art::Swords, 35, 10);
                shot.life = 0;
                continue;
            }
            if (build.form(Art::Dragon) == Form::First)
            {
                crowd.within(shot.position, shot.radius, [&](Enemy& e) {
                    if (e.sentryUntil > frame) shot.life = 0;
                });
                if (!shot.life) continue;
            }
            // Sweep in the hero's moving frame, including the fast step of a dash.
            if (Battle::battlePointSegmentWithinRadius({}, shot.previous - player.previous,
                                                       shot.position - player.position, Player::Radius + shot.radius,
                                                       false))
            {
                wound(shot.damage, Counter::Mirror);
                show(Visual::Impact, shot.position, Art::Count, 28, 12);
                shot.life = 0;
            }
            continue;
        }
        if (shot.lob)
        {
            bool struck{};
            crowd.within(shot.position, shot.radius, [&](Enemy&) { struck = true; });
            if (struck || !shot.life)
            {
                ground(shot.position, shot.payloadRadius, shot.art, shot.damage, shot.payloadDuration, shot.cast);
                show(Visual::Impact, shot.position, shot.art, shot.payloadRadius * .48f, 14);
                shot.life = 0;
            }
            continue;
        }
        if (shot.flight == Flight::FireArc && shot.extra == 1 && shot.life == ticks(1.42f) - 31)
        {
            const auto dir = direction(shot.position - shot.home);
            const auto start = build.evolved(Art::Flames) ? shot.home : shot.position - dir * 72;
            if (auto* line = ground(shot.position + dir * 72, 26 * build.stats().size, shot.art, shot.damage / 2,
                                    ticks(3), shot.cast))
            {
                line->start = start;
                line->effect = GroundEffect::FireLine;
            }
        }
        if (shot.flight == Flight::Petal && build.evolved(shot.art) && shot.life % 12 == 0 && shot.life > 40
            && shot.life < ticks(1.42f) - 10)
            ground(shot.position, 52, shot.art, shot.damage / 4, ticks(1.2f), shot.cast);
        crowd.within(shot.position, shot.radius, [&](Enemy& enemy) {
            if (!shot.pierce || std::ranges::contains(shot.contacts, enemy.serial)) return;
            const bool wasChilled = enemy.chilled();
            const bool wasPoisoned = enemy.unit->status.has(BattleStatusKind::Poison);
            shot.contacts[shot.hits++] = enemy.serial;
            --shot.pierce;
            if (!flightContact(shot, enemy)) return;
            if (shot.hits == 1 || enemy.strong()) show(Visual::Impact, enemy.position, shot.art, 35, 11);
            // 劍上霜 combo: Swords hitting a chilled enemy erupt a Frost-Sword Shatter Nova!
            if (shot.cast.valid() && shot.art == Art::Swords && !shot.comboTriggered && wasChilled
                && build.comboActive(Combo::FrostSword))
            {
                shot.comboTriggered = true;
                const float novaR = 108.f * build.stats().size;
                freeze(enemy.position, novaR, ticks(.65f), std::max(10, shot.damage * 2 / 3));
                feedback.combo = true;
                feedback.shake = std::max(feedback.shake, 4.2f);
            }
            // 焚心蠱 combo: Flames hitting a poisoned enemy trigger a Toxic Flame Detonation!
            if (shot.cast.valid() && shot.art == Art::Flames && !shot.comboTriggered && wasPoisoned
                && build.comboActive(Combo::FlameVenom))
            {
                shot.comboTriggered = true;
                const float blastR = 100.f * build.stats().size;
                pulse(enemy.position, blastR, Art::Flames, shot.damage * 9 / 10, 4.f, shot.cast);
                ground(enemy.position, 64 * build.stats().size, Art::Flames, shot.damage / 3, ticks(1.4f), shot.cast);
                feedback.combo = true;
                feedback.shake = std::max(feedback.shake, 4.5f);
            }
            // 百毒穿心 combo: Meridians hitting a poisoned enemy bursts 2 homing venom needles!
            if (shot.cast.valid() && shot.art == Art::Meridians && !shot.comboTriggered && wasPoisoned
                && build.comboActive(Combo::MeridianVenom))
            {
                shot.comboTriggered = true;
                const auto venomCast = battle.multiHit(*player.unit, catalog.move(Art::Venom).ID);
                int fired{};
                crowd.within(enemy.position, 280, [&](Enemy& near) {
                    if (fired >= 2 || near.serial == enemy.serial) return;
                    Pointf dir = direction(near.position - enemy.position);
                    if (!dir.x && !dir.y) return;
                    ++fired;
                    Missile needle{enemy.position,
                                   dir * (620.f / TickRate),
                                   Art::Venom,
                                   shot.damage * 3 / 4,
                                   13 * build.stats().size,
                                   34,
                                   2};
                    needle.cast = venomCast;
                    needle.targetSerial = near.serial;
                    needle.comboTriggered = true;
                    needle.flight = Flight::Needle;
                    fragments_.push_back(needle);
                });
                if (fired) feedback.combo = true;
            }
            if (shot.cast.valid() && shot.art == Art::Meridians && enemy.strong() && build.harmonious(shot.art))
                drawIn(enemy.position, 160 * build.stats().size, shot.art);
            if (shot.art == Art::Flames && shot.hits == 1 && build.harmonious(shot.art))
                ground(enemy.position, 65 * build.stats().size, shot.art, shot.damage / 3, ticks(2), shot.cast);
            // Ricochet toward the nearest unhit enemy!
            if (shot.bounces > 0 && shot.pierce > 0)
            {
                Enemy* next{};
                float best = 300.f * 300.f;
                crowd.within(enemy.position, 300.f, [&](Enemy& other) {
                    if (std::ranges::contains(std::span(shot.contacts).first(shot.hits), other.serial)) return;
                    const float d2 = lengthSquared(other.position - enemy.position);
                    if (d2 < best)
                    {
                        best = d2;
                        next = &other;
                    }
                });
                if (next)
                {
                    const float speed = shot.velocity.norm();
                    const auto aim = direction(next->position - shot.position);
                    if (aim.x || aim.y) shot.velocity = aim * speed;
                    --shot.bounces;
                }
            }
            if (shot.split && shot.hits == 1)
            {
                Enemy* other{};
                float best = 360 * 360;
                crowd.within(shot.position, 360, [&](Enemy& e) {
                    if (shot.volley && std::ranges::contains(shot.volley->targets, e.serial)) return;
                    const auto d = lengthSquared(e.position - shot.position);
                    if (d < best)
                    {
                        other = &e;
                        best = d;
                    }
                });
                auto aim = other ? direction(other->position - shot.position) : direction(shot.velocity);
                if (!aim.x && !aim.y) aim = direction(shot.velocity);
                if (auto* part = launch(shot.position, aim, shot.art, shot.damage, 3, 600, shot.radius, shot.cast))
                {
                    part->life = 42;
                    part->volley = shot.volley;
                }
            }
        });
        if (!shot.pierce && (!shot.returning || shot.life <= ReturnFrame)) shot.life = 0;
        if (!shot.life) finishFlight(shot);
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
    const auto form = build.form(Art::Taiji);
    const bool evolved = build.evolved(Art::Taiji);
    field.absorbed = std::min(3, field.absorbed + deflect(field.position, field.radius));
    if (field.life) return;
    const bool inside = lengthSquared(field.position - player.position) <= field.radius * field.radius;
    if (form == Form::Second && !inside) return;
    if (form == Form::First || form == Form::Second)
    {
        int held{};
        crowd.within(field.position, field.radius, [&](Enemy&) { ++held; });
        field.absorbed = std::min(3, field.absorbed + (form == Form::First ? field.sequence : held) / 3);
    }
    const int power = field.damage * (2 + field.absorbed) / 2;
    if (form == Form::Hidden)
    {
        releaseTaiji(player.heading, false);
        taiji_ = field;
        taiji_->damage = power;
    }
    else
    {
        pulse(field.position, field.radius, Art::Taiji, power, 10, field.cast);
        if (evolved && form == Form::First)
        {
            auto previous = field.position;
            for (auto it = field.trail.rbegin(); it != field.trail.rend(); ++it)
            {
                show(Visual::Beam, previous, field.art, field.radius * .48f, 14, *it);
                previous = *it;
            }
            for (auto& e : crowd.enemies)
            {
                previous = field.position;
                for (auto it = field.trail.rbegin(); it != field.trail.rend(); ++it)
                {
                    if (Battle::battlePointSegmentWithinRadius(e.position, previous, *it,
                                                               e.radius + field.radius * .48f))
                    {
                        strike(e, field.art, power, 0, *it - previous, field.cast);
                        break;
                    }
                    previous = *it;
                }
            }
        }
        if (evolved && form == Form::Second)
            if (auto* f = ground(field.position, field.radius, Art::Taiji, 0, ticks(1.05f), field.cast))
                f->effect = GroundEffect::GuardCircle;
    }
    if (evolved && field.absorbed) restore(field.absorbed * 2);
    if (((build.harmonious(Art::Taiji) && field.absorbed) || (form == Form::Hidden && field.absorbed >= 3))
        && player.held == Counter::Count)
    {
        player.held = Counter::Mirror;
        player.borrowedPower = 6 * field.absorbed;
        playerCue(BattleCommonVfx::StatusMana);
    }
}

void Combat::placeStone(Pointf point, const Cast& cast)
{
    constexpr Art art = Art::Board;
    const auto form = build.form(art);
    const float radius = (150.f + 12 * build.rank(art)) * build.stats().size;
    const int damage = powerOf(art);
    if (form == Form::First)
    {
        const bool rotated = stones_ == 3;
        if (rotated)
            std::ranges::rotate(board_, board_.begin() + 1);
        else
            ++stones_;
        board_[stones_ - 1] = point;
        // Each four-bit row holds one stone's edges, with bit 3 always
        // reserved for the player. Shift surviving edges when stone 0 retires.
        if (rotated)
            for (auto& e : crowd.enemies)
                e.boardLines = ((e.boardLines & (1u << 6)) >> 5) | ((e.boardLines & 0x880u) >> 4);
        pulse(point, 42, art, damage, 0, cast);
        finishStone(point, radius, damage, cast);
        return;
    }
    if (form == Form::Second) std::erase_if(fields, [](const Field& f) { return f.effect == GroundEffect::Stone; });
    std::vector<int> used;
    const auto drop = [&](Pointf pos, Pointf partner) {
        auto* f = ground(pos, radius, art, damage, form == Form::Second ? ticks(60) : ticks(.5f), cast);
        if (!f) return;
        if (form == Form::Second) f->effect = GroundEffect::Stone;
        if (form == Form::Hidden)
        {
            crowd.within(pos, radius, [&](Enemy& e) {
                if (used.size() < 8 && !std::ranges::contains(used, e.serial))
                {
                    f->actors.push_back(e.serial);
                    used.push_back(e.serial);
                }
            });
            if (build.evolved(art) && lengthSquared(pos - partner) > .001f)
            {
                f->start = partner;
                f->sequence = 1;
            }
        }
    };
    drop(point, player.position);
    if (build.evolved(art) && form != Form::None) drop(player.position, point);
    if (form == Form::Second) pulse(point, 50, art, damage / 2, 0, cast);
}

void Combat::advanceBoard()
{
    const int count = stones_ + build.evolved(Art::Board);
    const auto point = [&](int i) { return i == stones_ ? player.position : board_[i]; };
    const float width = 14 * build.stats().size;
    for (auto& e : crowd.enemies)
    {
        if (!e.unit->alive) continue;
        unsigned inside{};
        for (int i = 0; i < count; ++i)
            for (int j = i + 1; j < count; ++j)
                if (Battle::battlePointSegmentWithinRadius(e.position, point(i), point(j), width + e.radius))
                    inside |= 1u << (i * 4 + (j == stones_ ? 3 : j));
        if (inside & ~e.boardLines)
        {
            const auto cast = followUp(Art::Board);
            strike(e, Art::Board, powerOf(Art::Board), 0, {}, cast);
            show(Visual::Impact, e.position, Art::Board, 45, 12);
        }
        e.boardLines = inside;
    }
}

void Combat::triggerBoard()
{
    for (auto& field : fields)
        if (field.effect == GroundEffect::Stone && field.life)
        {
            field.life = 0;
            resolveBoard(field);
        }
}

void Combat::finishStone(Pointf center, float radius, int power, const Cast& cast)
{
    if (build.harmonious(Art::Board)) pulse(center, radius * .55f, Art::Board, power, 3, cast);
    if (build.comboActive(Combo::BoardTaiji))
    {
        deflect(center, radius);
        drawIn(center, radius, Art::Taiji);
        feedback.combo = true;
    }
}

void Combat::resolveBoard(const Field& field)
{
    const auto pattern = boardPattern();
    const auto center = field.position;
    if (build.form(Art::Board) == Form::Hidden)
    {
        finishStone(center, field.radius, field.damage, field.cast);
        for (auto serial : field.actors)
        {
            auto it = std::ranges::find(crowd.enemies, serial, &Enemy::serial);
            if (it == crowd.enemies.end()) continue;
            lineStrike(it->position, center, pattern.width, Art::Board, field.damage, field.cast);
            if (field.sequence) lineStrike(center, field.start, pattern.width, Art::Board, field.damage, field.cast);
        }
        return;
    }
    std::array<Pointf, 4> arms;
    for (int i = 0; i < pattern.lines; ++i)
    {
        arms[i] = pattern.axis(i) * field.radius;
        show(Visual::Chain, center - arms[i], Art::Board, 0, 16, center + arms[i]);
    }
    finishStone(center, field.radius, field.damage, field.cast);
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

void Combat::updateSpecialField(Field& f)
{
    const auto center = f.position;
    const float r = f.radius;
    switch (f.effect)
    {
    case GroundEffect::Stone: break;
    case GroundEffect::SunMark:
        if (lengthSquared(player.previous - player.position) > .001f) f.life = 0;
        break;
    case GroundEffect::GuardCircle: deflect(center, r); break;
    case GroundEffect::Flower:
        if (!f.life)
        {
            show(Visual::Ring, center, f.art, r, 18);
            crowd.within(center, r, [&](Enemy& e) {
                const auto delta = e.position - center;
                if (lengthSquared(delta) >= r * r * .16f || e.unit->status.has(BattleStatusKind::Ice))
                    strike(e, f.art, f.damage, 3, delta, f.cast);
            });
        }
        break;
    case GroundEffect::IceCore:
        if (!f.life)
        {
            show(Visual::Flash, center, Art::Frost, r, 24);
            crowd.within(center, r, [&](Enemy& e) {
                if (!e.strong()) immobilize(e, player, BattleStatusKind::Ice, ticks(.65f));
            });
        }
        break;
    case GroundEffect::Spark:
        if (!f.life)
        {
            auto e = std::ranges::find(crowd.enemies, f.sequence, &Enemy::serial);
            if (e == crowd.enemies.end() || !e->unit->alive) break;
            const int ailments = int(e->chilled()) + e->unit->status.has(BattleStatusKind::Bleed)
                                 + e->unit->status.has(BattleStatusKind::Poison);
            show(Visual::Chain, e->position - Pointf{0, 500}, f.art, 0, 18, e->position);
            strike(*e, f.art, f.damage, 2, {}, f.cast);
            for (int j = 0; j < std::min(f.absorbed, ailments); ++j)
            {
                show(Visual::Chain, e->position + Pointf{j ? 125.f : -125.f, -280}, f.art, 0, 18, e->position);
                strike(*e, f.art, f.damage, 0, {}, battle.singleHit(*player.unit));
            }
        }
        break;
    case GroundEffect::Frost:
        crowd.within(center, r, [&](Enemy& e) {
            if (!e.frostExit && !e.chilled()) strike(e, Art::Frost, f.damage / 2, 0, {}, f.cast);
            e.frostExit = true;
            e.frostPatch = frame;
        });
        break;
    case GroundEffect::FireLine:
        crowd.within((center + f.start) * .5f, (center - f.start).norm() * .5f + r, [&](Enemy& e) {
            if (e.burning > frame || !Battle::battlePointSegmentWithinRadius(e.position, center, f.start, r + e.radius))
                return;
            e.burning = frame + ticks(2);
            strike(e, f.art, f.damage * 2, 0, {}, f.cast);
        });
        break;
    case GroundEffect::Embers:
    case GroundEffect::PoisonPool:
    case GroundEffect::PoisonAura:
    case GroundEffect::Default:
        if ((f.duration - f.life) % 18 != 1) break;
        secondary_ = true;
        crowd.within(center, r, [&](Enemy& e) {
            strike(e, f.cast.valid() ? f.art : Art::Count, f.damage, 0, {}, f.cast, f.emitter);
            if (f.effect == GroundEffect::Embers && e.fireSeed > frame) ignite(e);
        });
        secondary_ = false;
        break;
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
        if (!field.life) continue;
        if (field.follows)
        {
            if (field.art == Art::Taiji && build.evolved(Art::Taiji) && field.life % 6 == 0
                && (field.trail.empty() || lengthSquared(field.position - field.trail.back()) > 1))
                field.trail.push_back(field.position);
            field.position = player.position;
        }
        --field.life;
        if (field.hostile)
        {
            if (field.life) continue;
            if (lengthSquared(field.position - player.position) < field.radius * field.radius)
                wound(field.damage, Counter::Quake, field.affliction);
            show(Visual::Ring, field.position, Art::Count, field.radius, 22);
        }
        else if (field.effect != GroundEffect::Default || field.art == Art::Venom || field.art == Art::Flames)
            updateSpecialField(field);
        else if (field.art == Art::Taiji)
        {
            const auto form = build.form(Art::Taiji);
            if (form == Form::First || form == Form::Second)
                crowd.within(field.position, field.radius, [&](Enemy& e) {
                    if (form == Form::First && lengthSquared(player.position - player.previous) < .001f) return;
                    if (std::ranges::contains(field.actors, e.serial)) return;
                    if (form == Form::First
                        && lengthSquared(e.position - field.position) < field.radius * field.radius * .5f)
                        return;
                    field.actors.push_back(e.serial);
                    ++field.sequence;
                    if (!e.strong())
                        e.momentum +=
                            form == Form::First ? -player.heading * 10 : direction(field.position - e.position) * 9;
                });
            advanceTaiji(field);
        }
        else if (field.art == Art::Board)
        {
            if (!field.life) resolveBoard(field);
        }
        else if (!field.life)
        {
            if (field.art == Art::Stars)
            {
                crowd.within(field.position, field.radius, [&](Enemy& e) {
                    if (field.radius <= 90
                        || lengthSquared(e.position - field.position) > field.radius * field.radius * .45f)
                        strike(e, Art::Stars, field.damage, 10, e.position - field.position, field.cast);
                });
                show(Visual::Ring, field.position, Art::Stars, field.radius, 18);
                if (field.radius > 90) deflect(field.position, field.radius);
            }
            else
                pulse(field.position, field.radius, field.art, field.damage, 6.f, field.cast);
            if (field.art == Art::Blade && field.sequence > 1)
                crowd.within(field.position, field.radius, [&](Enemy& e) {
                    if (auto* bleed = e.unit->status.find(BattleStatusKind::Bleed))
                        bleed->stacks =
                            std::max(bleed->stacks, std::min(field.sequence, bleed->stackLimit.value_or(3)));
                });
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
        if (belowPercent(player.unit->vitals.hp, build.stats().life, Balance::LowLife) && frame % ticks(3) == 0)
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
            if (player.unit->shield < 18) grantShield(18);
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
    advanceForms();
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
        if (art == Art::Sun && ((build.form(art) == Form::Second && sunCharge() < 1)
            || (sunOrigin_ && player.dash))) continue;
        const float range = castRange(art);
        const auto selectTarget = [&] { return crowd.nearest(player.position, range, false, manualAim); };
        auto* target = selectTarget();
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
            if (auto* next = selectTarget())
            {
                cast(art, *next, range);
                ++record.twinProcs;
            }
        }
        if (expedition.hero == Hero::Imp && ++heroCounter_ % 3 == 0)
        {
            if (auto* next = selectTarget())
            {
                cast(art, *next, range);
                ++record.twinProcs;
            }
        }
        if (build.has(Trait::Echo) && ++echoCasts_ % 5 == 0) burst(Art::Bell, 8, 20 + player.level);
        delay = build.cooldown(art, rank);
        if (expedition.hero == Hero::Swordsman && frame < heroBuffUntil_) delay = delay * 4 / 5;
        if (art == Art::Blood && build.harmonious(art) && belowPercent(player.unit->vitals.hp, build.stats().life, Balance::LowLife))
            delay = delay * 100 / (100 + Balance::BloodRate);
    }
    // Landing and cast effects happen after the missile update. Clear these
    // arrows before drawing their trails or lighting the environment.
    if (deflected_) retireMissiles();
}
} // namespace KysChess::Swarm
