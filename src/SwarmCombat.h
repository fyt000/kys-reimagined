#pragma once

#include "SwarmWorld.h"
#include "battle/BattleAttackForm.h"
#include "battle/BattleCommonVfx.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <optional>
#include <vector>

namespace KysChess::Swarm
{
enum class Kind { Foot, Runner, Guard, Archer, Rider, Elite, Boss, Echo, Keeper, Champion, Duelist };
enum class Visual { Impact, Ring, Chain, Number, Dash, Flash, PlayerCue };
enum class Loot { Jade, Medicine, Magnet, Coin, Chest };

struct Player
{
    static constexpr float Radius = 13;
    Pointf position;
    Pointf facing{1, 1};
    Pointf heading{1, 0};
    float stride{};
    int hp{};
    float xp{};
    int level = 1;
    int immunity{};
    int dash{};
    bool landed{};
    int dashDelay{};
    Counter held = Counter::Count;
    int borrowedPower{};
    bool borrowedThisDash{};
    int lastWound{};
    int lastCast = -100;
    Art casting{};
    bool revived{};
    Table<Art, int> cooldown{};
    Table<Art, int> damage{};
    Pointf previous = position;
    float previousStride = stride;
};

struct Enemy
{
    Pointf position;
    Pointf momentum;
    Pointf aim;
    int serial{};
    int head{};
    Kind kind{};
    float radius{};
    float speed{};
    float stride{};
    int hp{};
    int maxHp{};
    int power{};
    int cooldown{};
    int winding{};
    int charging{};
    int slowed{};
    int frozen{};
    int flash{};
    int phase{};
    int guard{};
    int finalDamage{};
    Pointf impact;
    int style{};
    int pattern{};
    int poison{}, poisonDamage{};
    int lastCounter{};
    Pointf previous = position;
    float previousStride = stride;
    bool strong() const
    {
        return kind == Kind::Boss || kind == Kind::Elite || kind == Kind::Keeper ||
            kind == Kind::Champion || kind == Kind::Duelist;
    }
    bool charges() const
    {
        return kind == Kind::Boss || kind == Kind::Rider || kind == Kind::Duelist ||
            (kind == Kind::Champion && style == 0);
    }
    int chargeLength() const { return kind == Kind::Boss || kind == Kind::Champion ? 42 : 31; }
    static constexpr float ChargeStep = 10.2f;
    int volleySpread() const { return kind == Kind::Keeper ? 3 : kind == Kind::Elite ? 2 : 0; }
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
    int head{};
    Kind kind{};
    bool right{};
    float height{};
    int sequence{};
    int grounded{};
    Pointf previous = position;
    float previousHeight = height;
    float opacity() const { return std::min(1.f, float(Rest + Fade - grounded)/Fade); }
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
    bool secondary{};
    // Piercing shots hit each unique target once per pass, even across enemy compaction.
    std::array<int, 16> contacts{};
    int hits{};
    Pointf previous = position;
};

struct Field
{
    Pointf position;
    float radius{};
    int life{};
    int duration{};
    Art art{};
    int damage{};
    bool hostile{};
    bool relic{};
    bool follows{};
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
    int value{};
    bool critical{};
    BattleCommonVfx cue = BattleCommonVfx::Count;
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
struct ReturnWave
{
    Counter move;
    Pointf origin;
    Pointf forward;
    float range;
    float slope;
    int power;
    int duration;
    int age{};

    Battle::BattleAttackForm form() const
    {
        return move == Counter::Edge ? Battle::BattleAttackForm::Fan : Battle::BattleAttackForm::Ring;
    }
    float radius(FrameSample sample = {}) const { return range * sample.tick(age) / duration; }
};

class Crowd
{
public:
    static constexpr int Capacity = 1600;
    std::vector<Enemy> enemies;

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
                    if (enemy.hp > 0 && lengthSquared(center - enemy.position) <= r * r) visit(enemy);
                }
    }
    Enemy* nearest(Pointf position, float range, bool preferStrong = false);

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

class Combat
{
public:
    Combat(Expedition expedition, const Table<Perk, int>& perks, const Battle::BattleAttackTagConfig& tags = {});

    Expedition expedition;
    ChessRunRandom random;
    Build build;
    World world;
    Player player;
    Crowd crowd;
    Record record;
    int frame{};
    int returns{};
    std::optional<ReturnWave> wave;
    std::vector<Missile> missiles;
    std::vector<Field> fields;
    std::vector<Effect> effects;
    static constexpr int BodyLimit = 144;
    std::vector<Fallen> bodies;
    std::vector<Pickup> loot;

    void advance();
    bool wound(int damage, Counter source = Counter::Edge);
    void returnMove();
    void restore(int amount);
    void dash();
    void hazard(Pointf position, float radius, int delay, int power);
    void shoot(Pointf from, Pointf velocity, int power);
    void explode(Pointf center);
    void spill(Pointf center, Art art);
    void shockwave();
    void knockAway(const Enemy& enemy);
    void drop(Pointf position, Loot kind, int value);
    int bellCount() const;
    Pointf bellPosition(int i, FrameSample sample = {}) const;
    void show(Visual kind, Pointf from, Art art, float radius, int duration,
        Pointf to = {}, int value = 0, bool critical = false);
    void playerCue(BattleCommonVfx cue, Art art, float radius, int duration);

private:
    float castRange(Art art) const;
    void cast(Art art, Enemy& target, float range);
    void launch(Pointf from, Pointf aim, Art art, int damage, int pierce, float speed,
        float radius, bool returning = false, bool split = false, bool secondary = false);
    void pageTechnique();
    void passiveTechniques();
    void burst(Art art, int count, int damage, bool passive = true);
    void deflect(Pointf center, float radius);
    void freeze(Pointf center, float radius, int duration, int damage = 0);
    void advanceWave();
    bool reflect(Missile& shot);
    void updateMissiles();
    void retireMissiles();
    void updateFields();
    void strike(Enemy& enemy, Art art, int damage, float push = 0, Pointf incoming = {});
    void advanceBodies();
    int pulse(Pointf center, float radius, Art art, int damage, float push, bool relic = false);
    void ground(Pointf position, float radius, Art art, int damage, int duration, bool relic = false, bool follows = false);
    int numberDelay_{};
    int bodySequence_{};
    int still_{}, echoCasts_{}, twinCasts_{};
    int nextPill_{};
    Battle::BattleAttackTagConfig tags_;
    bool deflected_{};
    std::vector<Missile> fragments_;
};
} // namespace KysChess::Swarm
