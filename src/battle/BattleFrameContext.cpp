#include "BattleFrameContext.h"
#include "BattlePresentation.h"

#include <cassert>

namespace KysChess::Battle
{

BattleFrameContext::BattleFrameContext(
    BattleRuntimeState& state, BattlePresentationFrame recycled, std::span<std::byte> storage,
    std::vector<BattleContactDamage>* contacts)
    : contacts(contacts), memory(storage.data(), storage.size()), output(std::move(recycled)), spawns(state.pending.beginSpawns())
{
    output.gameplayEvents.clear();
    output.logEvents.clear();
    output.visualEvents.clear();
    output.areas.clear();
    output.attackSoundIds.clear();
    output.rumbles.clear();
    output.blinkSoundCount = 0;

    if (contacts) return;
    poses.reserve(state.units.size());
    for (const auto& unit : state.units.all())
        poses.push_back({unit.id, unit.motion});
}

const BattleUnitMotion& BattleFrameContext::initialMotion(int unitId) const
{
    const auto pose = std::ranges::find(poses, unitId, &StartingPose::id);
    assert(pose != poses.end());
    return pose->motion;
}

}  // namespace KysChess::Battle
