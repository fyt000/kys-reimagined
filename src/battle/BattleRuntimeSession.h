#ifndef KYS_SRC_BATTLE_BATTLE_RUNTIME_SESSION_H
#define KYS_SRC_BATTLE_BATTLE_RUNTIME_SESSION_H

#include "BattleInitialization.h"
#include "BattleCore.h"
#include "BattlePresentation.h"
#include "BattleRuntimeState.h"

namespace KysChess::Battle
{

struct BattleRuntimeSessionCreationResult;

class BattleRuntimeSession
{
public:
    explicit BattleRuntimeSession(BattleRuntimeState runtime);

    static BattleRuntimeSessionCreationResult createInitialized(BattleSetup input);

    // Combat advances through runFrame; surrender terminates without advancing it.
    // Callers consume both results for presentation/reporting.
    BattlePresentationFrame runFrame();
    BattlePresentationFrame runFrame(BattlePresentationFrame recycledPresentation);
    BattlePresentationFrame surrender();
    void swapSetupUnitPositions(int firstUnitId, int secondUnitId);

    const BattleRuntimeState& runtime() const;
    const BattleRuntimeUnit& requireRuntimeUnit(int unitId) const;

    auto runtimeUnits() const
    {
        return runtime_.units.all();
    }

private:
    void endAsDefeat(BattleOutcome outcome, int frameNumber, BattlePresentationFrame& frame);
    BattleRuntimeState runtime_;
    BattleFrameRunner runner_;
    bool frameStarted_ = false;
};

struct BattleRuntimeSessionCreationResult
{
    BattleRuntimeSession session;
    BattleInitializationResult initialization;
};

}    // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_RUNTIME_SESSION_H
