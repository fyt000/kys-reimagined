#include "BattleEffectEventBridge.h"

#include "BattleRuntimeState.h"

#include <cassert>
#include <utility>

namespace KysChess::Battle
{

BattleEffectOwnedEvent::BattleEffectOwnedEvent(
    const BattleRuntimeState& runtime,
    BattleEffectEventHeaderInput header,
    EffectEvent event,
    EffectEventPayload payload)
    : data_{.event = event, .payload = std::move(payload)}
{
    const bool local = !header.participants.empty();
    units_.reserve(local ? header.participants.size() : runtime.units.size());
    if (local)
    {
        assert(std::ranges::is_sorted(header.participants));
        for (int id : header.participants)
            units_.push_back(makeEffectUnitSnapshot(runtime, runtime.units.require(id)));
    }
    else
        for (const auto& record : runtime.units.inIdOrder())
            units_.push_back(makeEffectUnitSnapshot(runtime, record));

    const BattleEffectReadView battle{units_, local};
    const auto* owner = battle.findUnit(header.ownerUnitId);
    assert(owner);
    data_.header = {
        .frame = header.frame,
        .eventOrdinal = header.eventOrdinal,
        .binding = {.kind = EffectSourceKind::Combo, .sourceId = -1, .ownerUnitId = owner->id, .sourceTeam = owner->team},
        .owner = owner,
        .battle = battle,
        .executionFrame = header.executionFrame,
    };

    if (const auto* cast = effectEventCastProvenance(data_.payload))
    {
        // No cast ID is assigned during planning, and no retainable work remains after resolution.
        data_.header.retainCastUntilDamageDescendants =
            runtime.castLifecycle.containsCast(cast->castId);
    }

    assert(BattleEffectSystem::eventPayloadMatches(context()));
}

EffectEventContext BattleEffectOwnedEvent::context() const &
{
    return EffectEventContext(data_);
}

EffectCommands dispatchEffects(BattleRuntimeState& runtime, const BattleEffectOwnedEvent& event)
{
    return BattleEffectSystem().dispatch(runtime, event.context(), runtime.random);
}

EffectCommands dispatchEffects(BattleRuntimeState& runtime, BattleEffectEventHeaderInput header,
    EffectEvent event, EffectEventPayload payload)
{
    return dispatchEffects(runtime, BattleEffectOwnedEvent(runtime, header, event, std::move(payload)));
}

}  // namespace KysChess::Battle
