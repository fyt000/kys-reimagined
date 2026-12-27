#ifndef KYS_SRC_CHESS_PREPARATION_MODEL_H
#define KYS_SRC_CHESS_PREPARATION_MODEL_H

#include "ChessBattleTerms.h"
#include "ChessGameContent.h"
#include "ChessRoleDefinition.h"
#include "ChessCombo.h"
#include "ChessProtagonist.h"
#include "ChessRewardRules.h"
#include "UiGestures.h"
#include "UiTypes.h"

#include <algorithm>
#include <cassert>
#include <optional>
#include <span>
#include <string>

namespace KysChess
{

inline bool chessAllianceChoiceAvailable(const ChessSessionState& state, const ChessGameContent& content)
{
    return state.talent == ChessTalentId::Alliance && state.selectedTalentComboId < 0
        && std::ranges::any_of(content.combos(), [&](const ComboDef& combo) {
            return ChessRewardRules::eligibleTalentCombo(content, combo);
        });
}

inline const ChessSessionPiece* chessProtagonistPiece(const ChessSessionState& state)
{
    for (const auto& [_, piece] : state.roster)
        if (piece.protagonist) return &piece;
    return nullptr;
}

inline bool chessProtagonistHasDisciplineChoice(const ChessSessionState& state)
{
    const auto* piece = chessProtagonistPiece(state);
    return piece && piece->protagonist->disciplineId < 0;
}

inline bool chessProtagonistHasLessonChoice(
    const ChessSessionState& state, const ChessGameContent& content, int teacherInstanceId = -1)
{
    if (state.talent != ChessTalentId::Protagonist) return false;
    return std::ranges::any_of(chessProtagonistChoices(state, content), [&](const auto& choice) {
        return choice.teacherInstanceId >= 0
            && (teacherInstanceId < 0 || choice.teacherInstanceId == teacherInstanceId);
    });
}

inline bool chessTalentNeedsAttention(const ChessSessionState& state, const ChessGameContent& content)
{
    return chessAllianceChoiceAvailable(state, content)
        || (state.talent == ChessTalentId::Protagonist && std::ranges::any_of(
            chessProtagonistChoices(state, content), [](const auto& choice) { return !choice.isSoloToggle(); }));
}

inline std::string chessLateBloomerSelectionDescription(const ChessGameContent& content, const ChessSessionPiece& piece)
{
    const auto& talent = content.balance().talent(ChessTalentId::LateBloomer);
    const auto* role = content.role(piece.roleId);
    assert(role);
    std::string text = std::format(
        "選定{}為本局唯一培養對象，選定後不可更換，出售不退還名額。\n"
        "目前 {}★ · {} 勝；達三星且滿 {} 勝時自動突破四星並套用升星加成。\n"
        "勝場計入既有勝場、出戰主線勝利與遠征首勝；合成保留資格並取最高勝場，第二枚同名棋子不獲資格。",
        role->Name, piece.star, piece.fightsWon, talent.evolutionWins);
    const int shield = talent.evolutionStatusShields.at(role->Cost - 1);
    if (shield > 0)
    {
        text += std::format("\n突破後開場獲得 {} 狀態護盾，可抵銷負面狀態時間。",
            BattleTerms::formatBattleSeconds(shield));
    }
    return text;
}

struct ChessPreparationCombo
{
    const ComboDef* definition{ };
    ChessComboProgress progress;
};

inline std::string chessCompactComboCount(const ChessComboProgress& progress)
{
    return progress.isAntiCombo ? std::format("獨/{}", progress.displayTargetCount)
                               : std::format("{}/{}", progress.effectiveCount, progress.displayTargetCount);
}

// Summary and full list share sorting so high-count inactive combos never displace active ones.
inline std::vector<ChessPreparationCombo> chessPreparationCombos(
    const ChessSessionState& state, const ChessGameContent& content)
{
    auto progresses = evaluateChessComboProgresses(state, content);
    std::vector<ChessPreparationCombo> result;
    for (std::size_t i = 0; i < progresses.size(); ++i)
        if (!content.combos()[i].isNpcOnly)
            result.push_back({&content.combos()[i], std::move(progresses[i])});
    std::ranges::stable_sort(result, std::greater{}, [](const auto& combo) {
        return std::pair{combo.progress.active, combo.progress.effectiveCount};
    });
    return result;
}

struct ChessCapacityTarget
{
    int id;
    std::string name;
    int points;
    int required;
    int missing() const { return required - points; }
};

// Capacity is a single, non-stacking slot. Use the closest upcoming threshold
// and its resolved cost, including talent adjustments.
inline std::optional<ChessCapacityTarget> chessCapacityTarget(std::span<const ChessPreparationCombo> combos)
{
    std::optional<ChessCapacityTarget> target;
    for (const auto& [combo, progress] : combos)
    {
        if (progress.isAntiCombo) continue;
        for (int i = progress.activeThresholdIndex + 1; i < int(combo->thresholds.size()); ++i)
        {
            const auto& rules = combo->thresholds[i].managementRules;
            if (!std::ranges::any_of(rules, [](const auto& rule) { return std::holds_alternative<DeploymentCapacityRule>(rule); }))
                continue;
            ChessCapacityTarget candidate{combo->id, combo->name, progress.effectiveCount, progress.requiredCounts[i]};
            if (!target || candidate.missing() < target->missing()) target = std::move(candidate);
            break;
        }
    }
    return target;
}

inline std::string chessDeploymentAdvice(int overflow, int benchCount, int benchSize)
{
    if (overflow == 0)
        return benchCount ? "選擇候補棋子，點「上陣」即可出戰。" : "先在商店招募一名棋子即可出戰。";
    const int needed = overflow - (benchSize - benchCount);
    if (needed > 0)
        return std::format("先騰出 {} 格候補，再讓 {} 人下陣。", needed, overflow);
    return std::format("讓 {} 名棋子下陣即可出戰。", overflow);
}

// Management stores only stable IDs; selling, merging, or refreshing never transfers an old selection to a new unit in the same slot.
struct ChessPreparationSelection
{
    int instanceId = -1;
    int shopSlot = -1;
    int shopRoleId = -1;

    void reconcile(const ChessSessionState& state)
    {
        const bool removed = instanceId >= 0 && !state.roster.contains(instanceId);
        const bool replaced = shopSlot >= 0 && (shopSlot >= int(state.shop.size()) || state.shop[shopSlot].roleId != shopRoleId);
        if (removed || replaced) *this = {};
    }
};

// First tap arms the action, second tap commits it; shared by touch purchases and sells.
// No timeout so players can finish reading; cleared on action switch, cancel, or opening a modal.
struct ChessPreparationConfirmation
{
    std::string armedKey;

    bool confirm(const std::string& key, bool required)
    {
        if (required && armedKey != key)
        {
            armedKey = key;
            return false;
        }
        reset();
        return true;
    }

    void reset() { armedKey.clear(); }
};

// Individual moves append to the destination. A swap keeps both display positions,
// even when earlier moves filled gaps in a different order on the battlefield.
struct ChessPreparationRosterOrder
{
    std::vector<int> deployed;
    std::vector<int> bench;

    void applyFormationOrder(const ChessAction& action)
    {
        if (action.type == ChessActionType::SetFormation) deployed.clear();
        if (action.type != ChessActionType::SetDeployment || action.chessInstanceIds.size() != deployed.size()) return;

        const auto selected = [&](int id) { return std::ranges::contains(action.chessInstanceIds, id); };
        for (int& id : deployed)
        {
            if (selected(id)) continue;
            const auto incoming = std::ranges::find_if(bench, selected);
            assert(incoming != bench.end());
            std::swap(id, *incoming);
        }
    }

    std::optional<ChessAction> reorder(const ChessSessionState& state, int instanceId, int targetSlot) const
    {
        const auto from = std::ranges::find(deployed, instanceId);
        assert(from != deployed.end());
        const auto sourceIndex = from - deployed.begin();
        const auto targetIndex = std::min(targetSlot, static_cast<int>(deployed.size()) - 1);
        if (sourceIndex == targetIndex) return std::nullopt;

        auto order = deployed;
        order.erase(order.begin() + sourceIndex);
        order.insert(order.begin() + targetIndex, instanceId);
        auto formation = state.formationSlots;
        auto next = order.begin();
        for (auto& id : formation)
            if (id >= 0) id = *next++;
        return ChessAction{ .type = ChessActionType::SetFormation, .chessInstanceIds = std::move(formation) };
    }

    void reconcile(const ChessSessionState& state)
    {
        const auto keep = [&](std::vector<int>& ids, bool active) {
            std::erase_if(ids, [&](int id) {
                const auto piece = state.roster.find(id);
                return piece == state.roster.end() || piece->second.deployed != active;
            });
        };
        keep(deployed, true);
        keep(bench, false);
        for (int id : state.formationSlots)
            if (id >= 0 && !std::ranges::contains(deployed, id)) deployed.push_back(id);
        for (const auto& [id, piece] : state.roster)
            if (!piece.deployed && !std::ranges::contains(bench, id)) bench.push_back(id);
    }
};

struct ChessPreparationPieceCard
{
    ChessSessionPiece piece;
    UiRect frame{};
    bool compact{};
};

struct ChessPreparationDrop
{
    enum class Kind { Bench, Lineup, Reorder, Swap };
    Kind kind;
    UiRect frame;
    int target{}; // Display index for reorder, piece instance ID for swap.
};

// Shop offers target a whole row. Only owned pieces can exchange with a visible card.
inline std::optional<ChessPreparationDrop> chessPreparationTransferAt(const ChessSessionPiece* source,
    bool canEnlist, UiPoint at, UiRect lineup, UiRect bench, std::span<const ChessPreparationPieceCard> cards)
{
    using enum ChessPreparationDrop::Kind;
    const bool toBench = bench.contains(at);
    if (!toBench && !lineup.contains(at)) return std::nullopt;
    if (source)
    {
        if (source->deployed != toBench || source->protagonist) return std::nullopt;
        if (!toBench && canEnlist) return ChessPreparationDrop{Lineup, lineup};
        for (const auto& card : cards)
        {
            if (!card.frame.contains(at)) continue;
            if (card.piece.protagonist) return std::nullopt;
            return ChessPreparationDrop{Swap, card.frame, card.piece.instanceId};
        }
    }
    return toBench ? ChessPreparationDrop{Bench, bench} : ChessPreparationDrop{Lineup, lineup};
}

struct ChessPreparationCardMotion
{
    UiRect from{ };
    UiRect to{ };
    double startedAt{ };
    static constexpr double duration = 220;

    bool active(double now) const { return now < startedAt + duration; }

    UiRect frame(double now) const
    {
        const double t = std::clamp((now - startedAt) / duration, 0.0, 1.0);
        const double eased = 1 - (1 - t) * (1 - t) * (1 - t);
        const auto interpolate = [eased](int start, int end)
        {
            return static_cast<int>(start + (end - start) * eased + 0.5);
        };
        return { interpolate(from.x, to.x), interpolate(from.y, to.y),
            interpolate(from.w, to.w), interpolate(from.h, to.h) };
    }
};

inline std::optional<int> chessPreparationPurchaseDestination(
    const ChessSessionState& state, const ChessActionResult& result)
{
    for (auto event = result.events.rbegin(); event != result.events.rend(); ++event)
    {
        if ((event->type == ChessSemanticEventType::ChessPurchased
                || event->type == ChessSemanticEventType::ChessMerged)
            && state.roster.contains(event->primaryId))
        {
            return event->primaryId;
        }
    }
    return std::nullopt;
}

// Explicit replacements exchange the pair in one action, in either drag direction.
inline ChessAction chessPreparationDeployment(const ChessSessionState& state, int instanceId, int otherId = -1)
{
    if (otherId >= 0)
    {
        assert(state.roster.at(instanceId).deployed != state.roster.at(otherId).deployed);
        if (state.roster.at(instanceId).deployed) std::swap(instanceId, otherId);
    }
    ChessAction action{ChessActionType::SetDeployment};
    for (const auto& [id, piece] : state.roster)
        if (piece.deployed && id != instanceId && id != otherId) action.chessInstanceIds.push_back(id);
    if (!state.roster.at(instanceId).deployed) action.chessInstanceIds.push_back(instanceId);
    return action;
}

}    // namespace KysChess

#endif // KYS_SRC_CHESS_PREPARATION_MODEL_H
