#pragma once

#include "BattlePostBattleSummary.h"
#include "BattleReport.h"
#include "ChessReplayVerifier.h"
#include "ChessSessionCheckpoint.h"
#include <map>

namespace KysChess
{
struct ReplayBattle
{
    BattlePostBattleSummary summary;
    BattleReport report;
};

struct ReplayStep
{
    std::string description;
    std::string change;
    int fight{};
    int money{};
    int experience{};
    int level{};
    std::vector<int> affected;
    bool upgrade{};
    std::unique_ptr<ReplayBattle> battle;
};

// Position k is the boundary after k decisions. The index is usable only after
// both the decision proofs and the save's independent snapshot pass verification.
class ChessReplayTimeline
{
public:
    ChessReplayTimeline(std::shared_ptr<const ChessGameContent> content, ChessSessionCheckpoint source);
    ChessReplayTimeline(const ChessReplayTimeline&) = delete;
    ChessReplayTimeline& operator=(const ChessReplayTimeline&) = delete;
    void advanceVerification();
    bool ready() const { return !audit_ && error_.empty(); }
    bool verifying() const { return audit_ != nullptr; }
    const std::string& error() const { return error_; }
    int verified() const { return int(steps_.size()) - 1; }
    int count() const { return int(source_.replay.decisions.size()); }
    const ReplayStep& step(int k) const { return steps_.at(k); }
    const ChessReplayDecisionRecord& decision(int k) const { return source_.replay.decisions.at(k - 1); }
    const std::vector<int>& chapters() const { return chapters_; }
    int jump(int k, int direction) const;
    std::unique_ptr<ChessGameSession> restore(int k) const;

private:
    void observe(const ChessReplayObservation& observation);
    struct Snapshot
    {
        ChessSessionState state;
        ChessRunRandomState random;
        ChessEvidenceHash evidence;
        ChessSha256 hash;
    };
    ChessSessionCheckpoint source_;
    std::shared_ptr<const ChessGameContent> content_;
    std::vector<ReplayStep> steps_;
    std::vector<int> chapters_{0};
    std::map<int, Snapshot> snapshots_;
    std::string rewardTitle_;
    std::string error_;
    std::unique_ptr<ChessReplayAudit> audit_;
};
}
