#ifndef KYS_SRC_BATTLE_BATTLE_CORE_H
#define KYS_SRC_BATTLE_BATTLE_CORE_H

#include <cstddef>
#include <vector>

namespace KysChess::Battle
{

struct BattleRuntimeState;
struct BattlePresentationFrame;

void cancelBattleRuntimeForBattleEnd(BattleRuntimeState& runtime, int frame);

class BattleFrameRunner
{
public:
    BattleFrameRunner();

    BattlePresentationFrame runFrame(BattleRuntimeState& runtime) const;
    BattlePresentationFrame runFrame(
        BattleRuntimeState& runtime,
        BattlePresentationFrame recycledPresentation) const;

private:
    static constexpr std::size_t FrameMemoryBytes = 256 * 1024;
    mutable std::vector<std::byte> frameMemoryStorage_;
};

}  // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_CORE_H
