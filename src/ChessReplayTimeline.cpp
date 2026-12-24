#include "ChessReplayTimeline.h"
#include "BattleSceneUnitStore.h"
#include "ChessGameContent.h"
#include "ChessProtagonist.h"
#include "ChessRoleDefinition.h"
#include "ChessSelectionData.h"
#include "HeadlessBattleRunner.h"
#include <algorithm>
#include <format>

namespace KysChess
{
ChessReplayTimeline::ChessReplayTimeline(std::shared_ptr<const ChessGameContent> content, ChessSessionCheckpoint source)
    : source_(std::move(source))
{
    steps_.reserve(count() + 1);
    audit_ = std::make_unique<ChessReplayAudit>(std::move(content), source_.replay,
        [this](const ChessReplayObservation& entry) { observe(entry); });
}

void ChessReplayTimeline::advanceVerification()
{
    audit_->step(64, 1200);
    if (!audit_->finished()) return;
    auto result = audit_->takeResult();
    audit_.reset();
    if (!result.verification.valid)
    {
        error_ = result.verification.message;
        return;
    }
    switch (source_.compareSnapshot(*result.reconstructedSession))
    {
    case ChessSnapshotMismatch::State: error_ = "最終局面與存檔不相符"; break;
    case ChessSnapshotMismatch::Random: error_ = "最終隨機狀態與存檔不相符"; break;
    case ChessSnapshotMismatch::Hash: error_ = "存檔完整性驗證失敗"; break;
    case ChessSnapshotMismatch::None: break;
    }
}

void ChessReplayTimeline::observe(const ChessReplayObservation& entry)
{
    const int k = int(entry.sequence);
    const auto& session = entry.session;
    const auto& state = session.state();
    auto& row = steps_.emplace_back();
    row.money = state.money;
    row.level = state.level + 1;
    row.experience = state.experience;
    row.fight = state.fight;
    if (!k)
    {
        content_ = session.sharedContent();
        row.description = "開局";
    }
    else
    {
        const auto& action = decision(k).action;
        const auto& prev = step(k - 1);
        row.description = entry.description;
        const auto add = [&](std::string text) {
            if (!row.change.empty()) row.change += " · ";
            row.change += text;
        };
        if (row.money != prev.money) add(std::format("{} → {} 金", prev.money, row.money));
        if (row.level != prev.level) add(std::format("等級 {} → {}", prev.level, row.level));
        else if (row.experience != prev.experience) add(std::format("經驗 {:+}", row.experience - prev.experience));
        using enum ChessActionType;
        if (action.type == SetDeployment) row.description = "調整出戰陣容";
        if (action.type == SetFormation) row.description = "調整陣形";
        if (action.type == ChooseReward) row.description = std::format("選擇獎勵「{}」", rewardTitle_);
        if (action.type == Equip && action.targetChessInstanceId >= 0) row.affected.push_back(action.targetChessInstanceId);
        if (action.type == ChooseLateBloomer) row.affected.push_back(action.chessInstanceId);
        for (const auto& event : entry.result->events)
        {
            using E = ChessSemanticEventType;
            if (event.type == E::FreeShopRefreshConsumed) add("免費刷新");
            if (event.merge)
            {
                row.affected.append_range(event.merge->consumedInstanceIds);
                if (!event.merge->transferredEquipmentInstanceIds.empty())
                    add(std::format("繼承 {} 件裝備", event.merge->transferredEquipmentInstanceIds.size()));
            }
            if (event.type == E::ChessPurchased || event.type == E::ChessMerged || event.type == E::LateBloomerEvolved)
            {
                row.affected.push_back(event.primaryId);
                if (event.type != E::ChessPurchased)
                {
                    row.upgrade = true;
                    if (const auto it = state.roster.find(event.primaryId); it != state.roster.end())
                        add(std::format("{} 升至 {} 星", session.content().role(it->second.roleId)->Name, it->second.star));
                }
            }
        }
        if (action.type == PrepareBattle || action.type == StartChallenge)
        {
            if (chapters_.back() != k - 1) chapters_.push_back(k - 1);
        }
        if (action.type == StartBattle)
        {
            const auto& result = *session.lastBattleResult();
            row.battle = std::make_unique<ReplayBattle>();
            row.battle->report = result.report;
            row.battle->summary = BattleSceneUnitStore::makePostBattleSummary(
                *session.presentationBattleRuntime(), result.report.battleResult());
        }
    }
    // The reward's title (and sometimes its piece) is only available before the choice.
    if (k < count() && decision(k + 1).action.type == ChessActionType::ChooseReward)
    {
        const auto& next = decision(k + 1).action;
        if (session.validateAction(next) == ChessRuleErrorCode::None)
        {
            if (state.phase == ChessSessionPhase::Management && state.talent == ChessTalentId::Protagonist)
            {
                const auto choices = chessProtagonistChoices(state, session.content());
                const auto choice = std::ranges::find(choices, next.rewardId, &ChessProtagonistChoice::id);
                rewardTitle_ = choice != choices.end() ? choice->label(state, session.content()) : next.rewardId;
            }
            else
            {
                const auto menu = chessRewardMenu(session);
                const auto card = std::ranges::find(menu.selection.cards, next.rewardId, &ChessSelectionItem::key);
                rewardTitle_ = card != menu.selection.cards.end() ? card->title : menu.selection.backLabel;
            }
        }
    }
    // Every seek starts on the same side of a battle as its destination.
    // Store the journal offset, never another copy of the growing decision list.
    if (k % 25 == 0 || row.battle || (k < count() && decision(k + 1).action.type == ChessActionType::StartBattle))
        snapshots_.emplace(k, Snapshot{state, session.random().state(), session.journal().evidenceHash(),
            chessStateHash(state, session.random())});
}

int ChessReplayTimeline::jump(int k, int direction) const
{
    if (direction > 0)
    {
        const auto next = std::ranges::upper_bound(chapters_, k);
        return next == chapters_.end() ? count() : *next;
    }
    const auto it = std::ranges::lower_bound(chapters_, k);
    return it == chapters_.begin() ? 0 : *std::prev(it);
}

std::unique_ptr<ChessGameSession> ChessReplayTimeline::restore(int k) const
{
    assert(ready() && k >= 0 && k <= count());
    const auto& [index, snapshot] = *std::prev(snapshots_.upper_bound(k));
    const auto& replay = source_.replay;
    ChessSessionCheckpoint checkpoint;
    checkpoint.state = snapshot.state;
    checkpoint.random = snapshot.random;
    checkpoint.replay.header = replay.header;
    checkpoint.replay.decisions.assign(replay.decisions.begin(), replay.decisions.begin() + index);
    checkpoint.snapshotHash = snapshot.hash;
    checkpoint.replay.footer = {snapshot.state.phase == ChessSessionPhase::Complete, snapshot.evidence,
        snapshot.hash, snapshot.state.fight};
    auto session = std::make_unique<ChessGameSession>(content_, replay.header.rootSeed, replay.header.options);
    if (checkpoint.restore(*session) != ChessCheckpointError::None) return {};
    for (int i = index + 1; i <= k; ++i)
    {
        assert(!step(i).battle);
        const auto& recorded = decision(i);
        const auto result = session->beginAction(recorded.action);
        if (!result.accepted || result.evidenceHash != recorded.evidenceHash) return {};
    }
    return session;
}
}
