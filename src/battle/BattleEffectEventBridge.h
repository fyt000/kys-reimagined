#ifndef KYS_SRC_BATTLE_BATTLE_EFFECT_EVENT_BRIDGE_H
#define KYS_SRC_BATTLE_BATTLE_EFFECT_EVENT_BRIDGE_H

#include "BattleDamageSystem.h"
#include "BattleRuntimeEffects.h"

#include <array>
#include <memory_resource>
#include <cstdint>
#include <optional>
#include <vector>

namespace KysChess::Battle
{

struct BattleRuntimeState;

// The caller owns the ordering policy.  In particular, eventOrdinal is never
// inferred from the frame or from an unrelated transaction identifier.
struct BattleEffectEventHeaderInput
{
    int frame{ };
    std::uint64_t eventOrdinal{ };
    int ownerUnitId = -1;
    std::optional<int> executionFrame;
    // Leave empty for board-wide rules. A local cast or contact lists its participants in ID order.
    std::span<const int> participants;
};

// Owns the poses, vitals and status flags for an event. Roster membership
// is borrowed from the battle for the duration of dispatch.
class BattleEffectOwnedEvent
{
public:
    BattleEffectOwnedEvent(
        const BattleRuntimeState& runtime,
        BattleEffectEventHeaderInput header,
        EffectEvent event,
        EffectEventPayload payload);

    BattleEffectOwnedEvent(const BattleEffectOwnedEvent&) = delete;
    BattleEffectOwnedEvent& operator=(const BattleEffectOwnedEvent&) = delete;

    EffectEventContext context() const&;
    EffectEventContext context() && = delete;
    EffectEventContext context() const&& = delete;

private:
    std::array<std::byte, 16 * 1024> buffer_;
    std::pmr::monotonic_buffer_resource memory_{buffer_.data(), buffer_.size()};
    std::pmr::vector<EffectUnitSnapshot> units_{&memory_};
    EffectEventData data_;
};

EffectCommands dispatchEffects(BattleRuntimeState& runtime, const BattleEffectOwnedEvent& event);

EffectCommands dispatchEffects(BattleRuntimeState& runtime, BattleEffectEventHeaderInput header,
    EffectEvent event, EffectEventPayload payload);

}    // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_EFFECT_EVENT_BRIDGE_H
