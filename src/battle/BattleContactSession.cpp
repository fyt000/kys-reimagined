#include "BattleContactSession.h"
#include "BattleCoreAttacks.h"
#include "BattleCoreDamage.h"
#include "BattleCoreEffects.h"
#include "BattleResourceRules.h"

#include <boost/scope/scope_exit.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <utility>

namespace KysChess::Battle
{
struct BattleContactSession::Storage
{
    BattleRuntimeState state;
    int capacity{};
    std::vector<int> freeSlots;
    std::vector<unsigned> generations;
    std::uint64_t nextCast = 1;
    std::uint64_t nextAttack = 1;
    std::vector<BattleContactDamage> receipts;
    std::array<std::byte, 65536> scratch;
    std::optional<BattleFrameContext> frame;

    void beginFrame()
    {
        BattlePresentationFrame previous;
        if (frame) previous = std::move(frame->output);
        receipts.clear();
        frame.emplace(state, std::move(previous), scratch, &receipts);
    }

    void beginContact()
    {
        receipts.clear();
        frame->contactChanges.clear();
        frame->semanticCues.clear();
    }

    void settle()
    {
        if (!state.pending.damage.empty()) CoreDetail::applyDamageAndLifecycle(state, *frame);
        assert(frame->commands.empty() && state.pending.attacks.empty());
    }
};

BattleContactSession::BattleContactSession(int capacity, unsigned seed) : storage_(std::make_unique<Storage>())
{
    auto& s = *storage_;
    s.capacity = capacity;
    s.state.random = BattleRuntimeRandom(seed);
    s.state.units.reserve(capacity);
    s.freeSlots.reserve(capacity);
    s.generations.resize(capacity);
    s.beginFrame();
}

BattleContactSession::~BattleContactSession() = default;

const BattleRuntimeState& BattleContactSession::runtime() const
{
    return storage_->state;
}

BattleRuntimeUnitRecord& BattleContactSession::enter(int team, int hp)
{
    auto& s = *storage_;
    auto& units = s.state.units;
    int id;
    if (s.freeSlots.empty())
    {
        id = int(units.size());
        assert(id < s.capacity);
        BattleRuntimeUnitRecord record;
        record.id = id;
        units.append(std::move(record));
    }
    else
    {
        id = s.freeSlots.back();
        s.freeSlots.pop_back();
    }
    ++s.generations[id];
    auto& unit = units.require(id);
    unit.alive = true;
    unit.team = team;
    unit.vitals = {hp, hp};
    return unit;
}

void BattleContactSession::retire(BattleRuntimeUnitRecord& unit)
{
    auto& s = *storage_;
    const int id = unit.id;
    assert(&unit == &s.state.units.require(id));
    // Persistent hit modifiers live outside the unit. Do not let a later
    // occupant inherit either side of a source-specific effect.
    std::erase_if(s.state.effectCommands.damageModifiers, [id](const auto& modifier) {
        return modifier.targetUnitId == id || modifier.eventSourceUnitId == id;
    });
    unit = {};
    unit.id = id;
    unit.alive = false;
    s.freeSlots.push_back(id);
}

// Contact events contain the caster and the struck actor. Exclude board
// searches, cast continuations and secondary attacks until the world can own them.
bool BattleContactSession::supports(const EffectRule& rule)
{
    using enum EffectEvent;
    if (rule.event != AttackCommitted && rule.event != MainHitBeforeDamage &&
        rule.event != HitBeforeDamage && rule.event != DamageResolved) return false;
    if (rule.observation != EffectObservationScope::Owner || rule.activationLimit) return false;
    if (rule.selector.requiredBoundMagic || rule.selector.requiredComboId || rule.scheduledMpBarReleaseOnly) return false;
    for (const auto& condition : rule.conditions)
    {
        if (std::holds_alternative<CastDistinctTargetCountAtLeastCondition>(condition) ||
            std::holds_alternative<AttackOrdinalEqualsCondition>(condition)) return false;
        if (const auto* check = std::get_if<EffectCheck>(&condition))
            if (*check == EffectCheck::EventTargetInCombo || *check == EffectCheck::LastLivingComboMember ||
                *check == EffectCheck::LastLivingAlly || *check == EffectCheck::TargetIsStatusHolder) return false;
    }
    using enum EffectSelectorKind;
    if (rule.selector.kind != Self && rule.selector.kind != HitTarget &&
        rule.selector.kind != AlliesUsingMartialCategory && rule.selector.kind != Allies) return false;
    return std::ranges::all_of(rule.actions, [&](const EffectAction& action) {
        if (const auto* application = std::get_if<ApplyStatusAction>(&action))
        {
            using enum BattleStatusKind;
            switch (application->status)
            {
            case Ice: case Stun: case Bleed: case Poison: case ColdPoison: case WitheredBone:
            case BattleSpirit: case SwordGuard: case Exposed: case NextAttackCritical: case DamageBlockLayer:
                return true;
            default: return false;
            }
        }
        if (const auto* change = std::get_if<ChangeResourceAction>(&action))
        {
            if (change->transferDestination || change->distinctHitLimit || change->healRequiresFullMp) return false;
            if (change->resource == BattleResource::Hp)
                return change->kind == ResourceChangeKind::Restore || change->kind == ResourceChangeKind::Grant;
            return change->resource == BattleResource::Shield || change->resource == BattleResource::StatusShield;
        }
        if (const auto* modifier = std::get_if<ModifyDamageAction>(&action))
            return (modifier->persistent() || rule.event == MainHitBeforeDamage || rule.event == HitBeforeDamage) &&
                modifier->operation != DamageModifierOperation::IgnoreDefensePercent &&
                modifier->operation != DamageModifierOperation::ExecuteBelowMaxHpPercent;
        return std::holds_alternative<RemoveStatusAction>(action);
    });
}

void BattleContactSession::bind(EffectSourceBinding source, const EffectRule& rule, bool emitterOnly)
{
    assert(supports(rule));
    auto& rules = storage_->state.effectRules;
    const auto index = rules.append(source, rule);
    rules.rules_[index].emitterOnly = emitterOnly;
}

void BattleContactSession::removeEquipment(EffectSourceBinding source)
{
    storage_->state.effectRules.removeEquipment(source);
}

BattleContactCast BattleContactSession::singleHit(const BattleRuntimeUnitRecord& source, int magicId)
{
    BattleContactCast result;
    auto& cast = result.cast_;
    cast = CoreDetail::plannedEffectCastProvenance(source.id, magicId, magicId >= 0);
    // The scene owns projectile lifetimes. No retained replay record or commit barrier is required.
    cast.rootCastId = cast.castId = BattleCastId{storage_->nextCast++};
    return result;
}

BattleContactCast BattleContactSession::multiHit(const BattleRuntimeUnitRecord& source, int magicId)
{
    auto cast = singleHit(source, magicId);
    cast.hits_ = std::make_shared<unsigned[]>(storage_->capacity);
    return cast;
}

BattleContactCast BattleContactSession::cast(BattleRuntimeUnitRecord& source, int magicId, int targetId)
{
    auto& s = *storage_;
    s.beginContact();
    auto cast = multiHit(source, magicId);
    const std::array participants{std::min(source.id, targetId), std::max(source.id, targetId)};
    auto header = CoreDetail::nextEffectEventHeader(s.state, source.id);
    header.participants = std::span(participants).subspan(source.id == targetId);
    auto commands = dispatchEffects(s.state, header, EffectEvent::AttackCommitted, CastEventData{cast.provenance(), targetId});
    CoreDetail::reduceEffectCommandBatches(s.state, *s.frame, commands);
    assert(s.state.pending.damage.empty());
    return cast;
}

BattleContactDamage BattleContactSession::hit(BattleRuntimeUnitRecord& target, const BattleContact& contact)
{
    auto& s = *storage_;
    const auto& cast = contact.cast.provenance();
    const auto& source = s.state.units.require(cast.sourceUnitId);
    assert(source.id != target.id && target.alive && contact.power > 0);
    s.beginContact();
    auto& emitter = s.state.effectRules.contactEmitter_;
    assert(!emitter && (!contact.emitter || contact.emitter->ownerUnitId == source.id));
    emitter = contact.emitter;
    boost::scope::scope_exit clearEmitter([&] { emitter.reset(); });
    BattleAttackHit event;
    event.unitId = target.id;
    event.provenance = {.cast = cast, .propagation = cast.propagation,
        .origin = BattleAttackOriginKind::Initial, .attackId = BattleAttackId{s.nextAttack++}, .rootAttack = true};
    auto& payload = event.payload;
    payload.attackSourceUnitId = source.id;
    payload.skillId = cast.magicId;
    payload.damageKind = cast.magicId >= 0 ? BattleDamageKind::Skill : BattleDamageKind::Physical;
    payload.primaryTargetUnitId = target.id;
    payload.position = target.motion.position;
    BattleHitResolutionInput input{
        .ignoreFacing = true, .impactStun = false,
        .attackerPosition = source.motion.position, .defenderPosition = target.motion.position,
        .defenderMaxHp = target.vitals.maxHp, .resolvedBaseDamage = contact.power,
        .attackerCriticalChancePct = contact.criticalChancePct,
        .attackerCriticalMultiplierPct = contact.criticalMultiplierPct};
    if (contact.reductionPct)
        input.incoming.beforeDefense.push_back({DamageModifierOperation::PercentAdd, -contact.reductionPct});
    const auto& hits = contact.cast.hits_;
    const auto generation = s.generations[target.id];
    const bool firstHit = source.team != target.team && (!hits || std::exchange(hits[target.id], generation) != generation);
    CoreDetail::resolveLocalContact(s.state, *s.frame, event, std::move(input), firstHit);
    s.settle();
    // Local hit rules produce statuses or resources. Only frame ticks deal independent damage.
    assert(s.receipts.size() <= 1);
    if (!s.receipts.empty()) return std::move(s.receipts.front());
    return {.result = {.attackerId = source.id, .defenderId = target.id}};
}

int BattleContactSession::heal(BattleRuntimeUnitRecord& target, int hp)
{
    return restoreBattleHp(storage_->state, target, hp);
}

void BattleContactSession::cleanse(BattleRuntimeUnitRecord& target)
{
    auto& s = *storage_;
    CoreDetail::reduceEffectCommand(s.state, {
        .metadata = {.binding = {.ownerUnitId = target.id, .sourceTeam = target.team}, .targetUnitId = target.id},
        .value = RemoveStatusAction{.negativeOnly = true},
        .execution = {.frame = s.state.movement.frame}});
}

std::span<const BattleContactChange> BattleContactSession::changes() const
{
    return storage_->frame->contactChanges;
}

std::span<const BattleContactDamage> BattleContactSession::advance()
{
    auto& s = *storage_;
    s.beginFrame();
    auto& state = s.state;
    const int next = state.movement.frame + 1;
    const auto deferred = CoreDetail::dispatchFrameAdvancedEffects(state, *s.frame, next);
    assert(deferred.empty());
    state.movement.frame = next;
    state.effectCommands.expireModifiers(next);
    BattleStatusSystem::tick(state.units);
    s.settle();
    return s.receipts;
}
} // namespace KysChess::Battle
