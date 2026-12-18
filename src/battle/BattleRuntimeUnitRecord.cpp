#include "BattleRuntimeUnitRecord.h"
#include <cstdint>

namespace KysChess::Battle
{

void BattleGuardCharges::advanceTo(int frame)
{
    assert(frame >= lastRecoveryFrame);
    const int periods = (frame - lastRecoveryFrame) / config.recoveryIntervalFrames;
    charges = static_cast<int>(std::min<std::int64_t>(config.maximumCharges,
        charges + static_cast<std::int64_t>(periods) * config.recoveryCharges));
    lastRecoveryFrame += periods * config.recoveryIntervalFrames;
}

void BattleRuntimeUnitRecord::resetMovement()
{
    movement = {};
    motion.clearImpulses();
}

}  // namespace KysChess::Battle
