#pragma once

#include "BattleDamageQueue.h"
#include "BattleRuntimeUnitRecord.h"

#include <memory>
#include <optional>
#include <span>

namespace KysChess::Battle
{
struct BattleRuntimeState;

// For scenes that own collision and movement. A cast can outlive its caster's
// animation, so its projectiles and fields carry the same origin to contact.
class BattleContactCast
{
public:
    const BattleCastProvenance& provenance() const { return cast_; }
    bool valid() const { return cast_.valid(); }

private:
    friend class BattleContactSession;
    BattleCastProvenance cast_;
    // Split shots and delayed fields share the cast's record until the last
    // one disappears. An enemy reusing a retired slot has a new generation.
    std::shared_ptr<unsigned[]> hits_;
};

struct BattleContact
{
    BattleContactCast cast;
    int power;
    int criticalChancePct{};
    int criticalMultiplierPct = 200;
    int reductionPct{};
    // A field can carry an item's hit effects without granting them to every attack.
    std::optional<EffectSourceBinding> emitter;
};

// A bounded roster with stable addresses. Local rules see the caster and the
// target of the current event. Frame effects observe the whole roster.
class BattleContactSession
{
public:
    BattleContactSession(int capacity, unsigned seed);
    ~BattleContactSession();

    const BattleRuntimeState& runtime() const;
    BattleRuntimeUnitRecord& enter(int team, int hp);
    void retire(BattleRuntimeUnitRecord& unit);
    static bool supports(const EffectRule& rule);
    void bind(EffectSourceBinding source, const EffectRule& rule, bool emitterOnly = false);
    void removeEquipment(EffectSourceBinding source);
    BattleContactCast cast(BattleRuntimeUnitRecord& source, int magicId, int targetId);
    BattleContactCast multiHit(const BattleRuntimeUnitRecord& source, int magicId);
    // Uncommitted contact such as a trap or a counter which hits each target once.
    BattleContactCast singleHit(const BattleRuntimeUnitRecord& source, int magicId = -1);
    BattleContactDamage hit(BattleRuntimeUnitRecord& target, const BattleContact& contact);
    int heal(BattleRuntimeUnitRecord& target, int hp);
    void cleanse(BattleRuntimeUnitRecord& target);
    // Both spans are valid until the next contact, cast or advance.
    std::span<const BattleContactChange> changes() const;
    std::span<const BattleContactDamage> advance();

private:
    struct Storage;
    std::unique_ptr<Storage> storage_;
};
} // namespace KysChess::Battle
