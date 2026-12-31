#pragma once

#include "SwarmCatalog.h"
#include "SwarmTechniques.h"
#include "SwarmWorld.h"
#include "battle/BattleAttackForm.h"
#include "battle/BattleFacing.h"
#include "BattleFloatingText.h"
#include "BattleStatusVfx.h"
#include "battle/BattleContactSession.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <numbers>
#include <optional>
#include <memory>
#include <string>
#include <vector>

namespace KysChess::Swarm
{
enum class Visual { Impact, Ring, Chain, Dash, Flash, Beam, Cleave };
enum class Loot { Jade, Medicine, Magnet, Coin, Chest };

struct Player
{
    static constexpr float Radius = 13;
    static constexpr int GuardDuration = ticks(.50f);
    static constexpr int PerfectParryWindow = ticks(.28f);
    static constexpr int ParryBuffDuration = ticks(2.5f);
    Pointf position;
    Pointf facing{1, 1};
    Pointf heading{1, 0};
    float stride{};
    Battle::BattleRuntimeUnitRecord* unit{};
    float xp{};
    int level = 1;
    int dash{};
    bool landed{};
    int dashDelay{};
    int guard{};
    int guardDelay{};
    int parryBuffUntil{};
    Counter held = Counter::Count;
    int borrowedPower{};
    bool borrowedThisDash{};
    int lastWound{};
    int lastHpLoss{};
    int lastCast = -100;
    Art casting{};
    bool revived{};
    Table<Art, int> cooldown{};
    Table<Art, int> damage{};
    Pointf previous = position;
    float previousStride = stride;
    BattleStatusVfx::Pulses cues;
    bool perfectParry() const { return guard > GuardDuration - PerfectParryWindow; }
};

struct Enemy
{
    Pointf position;
    Pointf momentum;
    Pointf aim;
    int serial{};
    Kind kind{};
    float radius{};
    float speed{};
    float stride{};
    Battle::BattleRuntimeUnitRecord* unit{};
    int power{};
    int cooldown{};
    int winding{};
    int windupFrames{};
    int charging{};
    int flash{};
    BattleStatusVfx::Pulses cues;
    int phase{};
    int phases = 1;
    int phaseFloor(int maxHp) const { return maxHp * (phases - phase - 1) / phases; }
    int finalDamage{};
    Pointf impact;
    Sect sect = Sect::Count;
    Posting post;
    int pattern{};
    bool pursuer{};
    bool diedPoisoned{};
    int lastCounter{};
    int launchedBy{}, launchUntil{}, pullUntil{};
    bool hitChampion{};
    // These marks belong to this spawn, never to a recycled battle slot.
    Battle::BattleCastId frostCast;
    int exposedUntil{}, bloodMark{}, fireSeed{}, burning{}, frostPatch{}, bellHits{}, bellShield{}, sentryUntil{};
    int meridianMark{}, swordVolley{}, swordSide{}, bellRings{}, lastBell = -1;
    unsigned boardLines{};
    bool frostExit{};
    Pointf previous = position;
    float previousStride = stride;
    bool captain() const { return post.captain && post.captain == serial; }
    const SectInfo& faction() const { return Sects[id(sect)]; }
    bool chilled() const { return unit->status.has(BattleStatusKind::ColdPoison) || unit->status.has(BattleStatusKind::Ice); }
    bool strong() const { return isStrong(kind); }
    void windUp(Pointf heading, int frames)
    {
        aim = heading;
        winding = windupFrames = frames;
    }
    bool charges() const
    {
        if (kind == Kind::Elite)
            return faction().formation == Formation::Wedge ||
                (faction().formation == Formation::Cross && pattern % 2 == 0);
        return kind == Kind::Boss || kind == Kind::Rider || kind == Kind::Duelist || hiddenOpponent(kind) ||
            (kind == Kind::Champion && faction().style == ChampionStyle::Sword);
    }
    int chargeLength() const { return kind == Kind::Boss || kind == Kind::Champion || hiddenOpponent(kind) ? 42 : 31; }
    static constexpr float ChargeStep = 10.2f;
    int volleySpread() const { return kind == Kind::Keeper ? 3 : kind == Kind::Elite && !charges() ? 2 : 0; }
    Pointf shotDirection(int i) const
    {
        const auto v = polar(i * .28f);
        return aim * v.x + perpendicular(aim) * v.y;
    }
};

struct Fallen
{
    static constexpr int Rest = ticks(1.28f);
    static constexpr int Fade = ticks(.62f);
    Pointf position;
    Pointf velocity;
    int fighter{};
    Kind kind{};
    Battle::FallenFacing impact;
    float height{};
    int sequence{};
    int grounded{};
    Pointf previous = position;
    float previousHeight = height;
    float opacity() const { return std::min(1.f, float(Rest + Fade - grounded)/Fade); }
};

enum class Flight { Normal, GreatSword, CrossSword, StoredSword, Outward, FrostShard, FireArc, Petal, Needle, LooseBell };

struct VolleyHits
{
    std::vector<int> targets;
    int flying{};
    bool flower{};
};

struct Missile
{
    Pointf position;
    Pointf velocity;
    Art art{};
    int damage{};
    float radius{};
    int life{};
    int pierce{};
    bool returning{};
    bool split{};
    // Piercing shots hit each unique target once per pass, even across enemy compaction.
    std::array<int, 16> contacts{};
    int hits{};
    Battle::BattleContactCast cast;
    Pointf previous = position;
    float distanceBeforeStep{};
    float accel{};
    float maxSpeed{};
    float curve{};
    int bounces{};
    bool lob{};
    float payloadRadius{};
    int payloadDuration{};
    int targetSerial{};
    bool comboTriggered{};
    Flight flight{};
    int group{}, extra{};
    std::shared_ptr<VolleyHits> volley;
    Pointf home;
    bool fixedHome{};

    float visibleLength(Pointf head) const
    {
        // New shots and split fragments already occupy their hit radius before the first step.
        return std::max(radius, distanceBeforeStep + (head - previous).norm());
    }
};

enum class GroundEffect { Default, PoisonPool, PoisonAura, Frost, Flower, IceCore, GuardCircle, Stone, Spark, Embers, FireLine, SunMark };

struct Field
{
    Pointf position;
    float radius{};
    int life{};
    int duration{};
    Art art{};
    int damage{};
    bool hostile{};
    bool follows{};
    Battle::BattleContactCast cast;
    BattleStatusKind affliction = BattleStatusKind::Count;
    std::optional<EffectSourceBinding> emitter;
    int absorbed{};
    GroundEffect effect{};
    Pointf start = position;
    int sequence{};
    std::vector<int> actors;
    std::vector<Pointf> trail;
};

struct Effect
{
    Visual kind{};
    Pointf position;
    Pointf end;
    Art art{};
    float radius{};
    int duration{};
    int life{};
    float slope{};
    Battle::BattleAttackForm contact{};
};

struct Pickup
{
    Pointf position;
    Loot kind{};
    int value{};
    bool pulled{};
    Pointf previous = position;
};

// All moving objects keep the two endpoints of the last fixed step. Drawing the
// same step at another phase never mutates the simulation or consumes randomness.
struct FrameSample
{
    float phase = 1.f;

    Pointf position(const auto& actor) const
    {
        return actor.position + (actor.previous - actor.position) * (1.f - phase);
    }
    float stride(const auto& actor) const { return std::lerp(actor.previousStride, actor.stride, phase); }
    float height(const Fallen& body) const { return std::lerp(body.previousHeight, body.height, phase); }
    float tick(int frame) const { return std::max(0.f, frame - 1 + phase); }
    float age(const auto& effect) const { return tick(effect.duration - effect.life) / effect.duration; }
};

// One travelling front, sampled at both ends of the physics step and again at display time.
struct WaveFront
{
    Pointf origin;
    Pointf forward;
    float range;
    float slope;
    int power;
    int duration;
    int age{};
    float radius(FrameSample sample = {}) const { return range * sample.tick(age) / duration; }
};

struct ReturnWave : WaveFront
{
    Counter move;
    Battle::BattleAttackForm form() const
    {
        return move == Counter::Edge ? Battle::BattleAttackForm::Fan : Battle::BattleAttackForm::Ring;
    }
};

struct PalmWave : WaveFront
{
    float push;
    Battle::BattleContactCast cast;
    std::vector<int> contacts;
    int lightningProcs{};
    int sequence{};
    bool returning{};
    std::optional<Pointf> collision;
};

struct BoardPattern
{
    float width;
    int lines;
    Pointf axis(int i) const { return polar(i * (std::numbers::pi_v<float> / lines)); }
};

class Crowd
{
public:
    static constexpr int Capacity = 1600;
    std::vector<Enemy> enemies;

    Crowd() { buckets_.fill(-1); next_.fill(-1); }
    void index(Pointf center);
    Pointf separation(int index) const;
    // Visitors may damage or mark enemies. Their positions and indices remain valid until the next movement pass.
    template<class Visitor>
    void within(Pointf center, float range, Visitor visit)
    {
        const float extent = range + MaxRadius;
        const int right = column(center.x + extent);
        const int bottom = row(center.y + extent);
        for (int y = row(center.y - extent); y <= bottom; ++y)
            for (int x = column(center.x - extent); x <= right; ++x)
                for (int i = buckets_[y * Side + x]; i != -1; i = next_[i])
                {
                    auto& enemy = enemies[i];
                    const float r = range + enemy.radius;
                    if (enemy.unit->vitals.hp > 0 && lengthSquared(center - enemy.position) <= r * r) visit(enemy);
                }
    }
    Enemy* nearest(Pointf position, float range, bool preferStrong = false, Pointf aimOffset = {});

private:
    static constexpr int MaxRadius = 36;
    static constexpr int Side = 64;
    static constexpr int Cell = 48;
    Pointf origin_;
    std::array<int, Side * Side> buckets_{};
    std::array<int, Capacity> next_{};
    int column(float x) const { return std::clamp(int((x - origin_.x) / Cell), 0, Side - 1); }
    int row(float y) const { return std::clamp(int((y - origin_.y) / Cell), 0, Side - 1); }
};

// The five mountain seals appear on their original floors in the Yuan-Ming tower.
struct TowerSeal
{
    int floor;
    const char* name;
    int color;
};
inline constexpr std::array TowerSeals{
    TowerSeal{2,"華山印",0}, TowerSeal{10,"泰山印",1}, TowerSeal{11,"恆山印",2},
    TowerSeal{12,"衡山印",0}, TowerSeal{13,"嵩山印",2}
};

struct TowerGate
{
    static constexpr int Touch = 36;
    TowerSeal seal;
    Pointf door;
    std::array<Pointf,3> keys;
    std::array<bool,3> taken{};
    bool hasKey() const { return taken[seal.color]; }
    void place(const World& world, Pointf center);
};

class Combat
{
public:
    Combat(Expedition expedition, const Table<Perk, int>& perks, const Catalog& catalog, Techniques links = {});

    const Catalog& catalog;
    Expedition expedition;
    ChessRunRandom random;
    Build build;
    World world;
    Battle::BattleContactSession battle;
    Player player;
    Crowd crowd;
    Record record;
    int frame{};
    int returns{};
    bool fengPatched{};
    bool fengInvited{};
    bool fengShielded() const { return fengInvited && !fengPatched && expedition.tier >= Tier::Veteran; }
    bool secretFound{};
    int starsDefeated{};
    std::optional<TowerGate> tower;
    std::optional<Pointf> hiddenMark() const
    {
        if (secretFound || record.seconds >= Stages[id(expedition.stage)].seconds) return {};
        if (expedition.stage == Stage::Peach && !fengInvited) return {};
        return world.hiddenSite();
    }
    struct Feedback
    {
        float shake{};
        int hitstop{};
        Art hitArt = Art::Count;
        bool crit{};
        bool kill{};
        bool strongKill{};
        bool parry{};
        bool shieldBreak{};
        bool combo{};
    };
    Feedback feedback;
    Pointf manualAim;
    std::optional<ReturnWave> wave;
    std::vector<PalmWave> palms;
    std::vector<Missile> missiles;
    std::vector<Field> fields;
    std::vector<Effect> effects;
    std::deque<BattleTextEffect> numbers;
    static constexpr int BodyLimit = 144;
    std::vector<Fallen> bodies;
    std::vector<Pickup> loot;

    void spawn(Enemy enemy, int hp, Appearance look = {});
    void rout(Enemy& enemy);
    void beginStep();
    void advance();
    void refreshBuild();
    void syncRecord();
    void onHealerVenomKill();
    void healerVenomSpread(Pointf center);
    bool onBeggarKill();
    void beggarWarcry();
    void onStrongKill();
    float heroMoveMultiplier() const;
    bool knowsHiddenForm(Art art) const
    {
        const auto stage = secretFor(art);
        return expedition.legacy.knows(stage) || (record.finds.shrine && stage == expedition.stage);
    }
    std::span<const TechniqueLink> techniques() const { return links_.skills; }
    void medicine(int amount);
    bool wound(int damage, Counter source = Counter::Edge, BattleStatusKind affliction = BattleStatusKind::Count);
    void returnMove();
    void restore(int amount);
    void dash();
    void guard();
    void hazard(Pointf position, float radius, int delay, int power, BattleStatusKind affliction = BattleStatusKind::Count);
    void shoot(Pointf from, Pointf velocity, int power);
    void explode(Pointf center);
    void spill(Pointf center, Art art);
    void shockwave();
    void knockAway(const Enemy& enemy);
    void drop(Pointf position, Loot kind, int value);
    int bellCount() const;
    Pointf bellPosition(int i, FrameSample sample = {}) const;
    BoardPattern boardPattern() const;
    bool looseBell(int index) const { return bellAway_[index] > frame; }
    int storedSwords() const { return swords_; }
    int swordGuards() const { return swordGuards_; }
    int fireLayers() const { return petals_; }
    int hostSerial() const { return host_; }
    int stoneCount() const { return stones_; }
    Pointf stone(int i) const { return board_[i]; }
    std::string formMeter(Art art) const;
    float sunCharge() const;
    void show(Visual kind, Pointf from, Art art, float radius, int duration, Pointf to = {}, float slope = 0,
        Battle::BattleAttackForm contact = Battle::BattleAttackForm::Ranged);
    void playerCue(BattleCommonVfx cue) { player.cues.trigger(cue, frame); }

protected:
    friend class Game;
    Combat(Expedition expedition, const Table<Perk, int>& perks, const Catalog& catalog, Techniques links, World layout);

private:
    void refreshDefenses();
    void grantShield(int amount);
    void contactCues(Enemy& target);
    void receive(Enemy& enemy, Art art, const Battle::BattleContactDamage& hit, Pointf impact);
    bool receiveWound(const Battle::BattleContactDamage& hit);
    void retaliate();
    void flushHeroReactions();
    float castRange(Art art) const;
    void cast(Art art, Enemy& target, float range);
    Missile* launch(Pointf from, Pointf aim, Art art, int damage, int pierce, float speed,
        float radius, const Battle::BattleContactCast& cast, bool returning = false, bool split = false,
        float accel = 0, float maxSpeed = 0, float curve = 0, int bounces = 0);
    void pageTechnique();
    void heroPassive();
    void passiveTechniques();
    void burst(Art art, int count, int damage, const Battle::BattleContactCast& cast = {});
    int deflect(Pointf center, float radius);
    void drawIn(Pointf center, float radius, Art art);
    void freeze(Pointf center, float radius, int duration, int damage = 0);
    void advanceWave();
    void advancePalms();
    bool reflect(Missile& shot);
    void updateMissiles();
    void retireMissiles();
    void updateFields();
    void resolveBoard(const Field& field);
    void advanceTaiji(Field& field);
    bool strike(Enemy& enemy, Art art, int damage, float push = 0, Pointf incoming = {},
        Battle::BattleContactCast cast = {}, const std::optional<EffectSourceBinding>& emitter = {});
    void advanceBodies();
    // The art supplies the visuals. Only a real cast carries skill rules and damage credit.
    int pulse(Pointf center, float radius, Art art, int damage, float push, const Battle::BattleContactCast& cast = {});
    void cloud(Pointf position, float radius, int damage, int duration, const EquipmentLink& item);
    Field* ground(Pointf position, float radius, Art art, int damage, int duration,
        const Battle::BattleContactCast& cast = {}, bool follows = false);
    using Cast = Battle::BattleContactCast;
    Cast followUp(Art art);
    int powerOf(Art art) const;
    void lineStrike(Pointf a, Pointf b, float width, Art art, int power, const Cast& cast);
    Pointf attackDirection(float range);
    void dischargeSwords(int count);
    void releaseLotus(int layers);
    void releaseThunder(bool perfect);
    void releaseTaiji(Pointf direction, bool counter);
    void onLanding();
    void advanceForms();
    void advanceBoard();
    void placeStone(Pointf point, const Cast& cast);
    void triggerBoard();
    void finishStone(Pointf center, float radius, int power, const Cast& cast);
    void ignite(Enemy& enemy);
    void formContact(Enemy& enemy, Art art, bool critical);
    void afterHealing(int before, int healed);
    void poisonPulse(Enemy& enemy, bool detonate);
    void bleedTick(Enemy& enemy, bool detonate);
    void castBlade(Pointf from, Pointf aim, float range, const Cast& cast);
    void castBell(const Cast& cast);
    void castStaff(Enemy& target, const Cast& cast);
    void castThunder(Enemy& target, const Cast& cast);
    void castVenom(Enemy& target, Pointf aim, const Cast& cast);
    void castSun(Pointf aim, float range, const Cast& cast);
    void castBlood(Pointf aim, float range, const Cast& cast);
    void castMeridians(Pointf aim, const Cast& cast);
    void castFlames(Pointf aim, const Cast& cast);
    void castSwords(Enemy& target, Pointf aim, const Cast& cast);
    bool flightContact(Missile& shot, Enemy& enemy);
    void bloom(const Missile& shot, Pointf center);
    void finishFlight(Missile& shot);
    void finishGreatSword(Missile& shot);
    void updateSpecialField(Field& field);

    // Only primary contacts feed other forms. Secondary hits still use the
    // original battle rules, damage attribution and boss phase gates.
    bool secondary_{};
    std::array<Pointf, 2> fistMarks_{};
    std::array<int, 2> fistTargets_{};
    int swords_{}, swordGuards_{}, swordVolley_{};
    std::optional<Pointf> shadow_, previousBlade_, dashBlade_, sunOrigin_;
    int host_{}, hostHits_{}, poisonCycle_{};
    Pointf hostPosition_;
    float poisonTravel_{};
    std::optional<Pointf> poisonTrail_;
    int volley_{}, palmSerial_{}, nextBellShield_{};
    int bellShield_{}, nextBell_{};
    std::array<int, 32> bellAway_{};
    int petals_{}, staffCharge_{}, thunderStored_{}, moonArrows_{};
    std::optional<Field> taiji_;
    bool sunReady_{}, bloodOath_{};
    int sunTarget_{}, sunHits_{}, bloodCharge_{}, bloodShield_{}, bloodExpiry_{};
    int stones_{};
    std::array<Pointf,3> board_{};
    Techniques links_;
    std::vector<bool> bound_;
    std::vector<int> equipped_;
    Battle::BattleRuntimeUnitRecord* hazards_{};
    std::vector<Enemy*> targets_;
    int nextShield_{};
    int tenacity_{};
    int numberDelay_{};
    int bodySequence_{};
    int still_{}, echoCasts_{}, twinCasts_{};
    int punches_{}, reversalUntil_{}, bellBladeCooldown_{};
    Pointf takeoff_;
    int nextPill_{};
    int heroStacks_{};
    int heroBuffUntil_{};
    int heroCharge_{};
    int heroCounter_{};
    int heroCooldown_{};
    bool heroToggle_{};
    bool heroRevived_{};
    bool pendingShift_{};
    bool shieldBroke_{};
    bool outcastReviveWave_{};
    bool foxTakeoff_{};
    bool updatingMissiles_{};
    int nearbyEnemies_{};
    const Battle::BattleAttackTagConfig& tags_;
    bool deflected_{};
    std::vector<Missile> fragments_;
};
} // namespace KysChess::Swarm
