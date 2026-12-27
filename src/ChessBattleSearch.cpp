#include "ChessBattleSearch.h"

#include "BattleSetupFactory.h"
#include "ChessJsonCodec.h"
#include "ChessReplayJson.h"
#include "ChessRuntimeConstants.h"
#include "ChessTournamentTasks.h"
#include "battle/BattlePresentation.h"
#include "battle/BattleRuntimeSession.h"

#include <map>
#include <optional>
#include <vector>

namespace KysChess::ProtocolDetail
{
namespace SearchDetail
{
struct Prefix
{
    std::size_t replay_sequence{};
    std::string evidence_hash;
    std::string state_hash;

    bool operator==(const Prefix&) const = default;
};

struct SearchParams
{
    Prefix prefix;
    std::vector<std::vector<glz::raw_json>> branches;
    int jobs = 1;
};

struct Trial
{
    std::optional<int> failed_index;
    std::optional<std::string> error_code;
    std::optional<std::vector<int>> map_candidates;
    std::string outcome;
    int end_frame{};
    int allies_alive{};
    int enemies_alive{};
};

struct SearchResult
{
    Prefix prefix;
    bool unverified = true;
    int requested_actions{};
    int evaluated_actions{};
    std::size_t simulated_battles{};
    std::vector<Trial> trials;
};

// Equal action prefixes share a state even if the caller interleaves the branches.
// Only the current path and the prepared leaves need to be kept in memory.
struct Node
{
    std::map<ChessAction, Node> children;
    std::vector<std::size_t> indices;

    void rejectLeaves(SearchResult& result, int depth, ChessRuleErrorCode error) const
    {
        for (const auto index : indices)
        {
            result.trials[index].failed_index = depth;
            result.trials[index].error_code = ruleErrorId(error);
        }
    }

    void reject(SearchResult& result, int depth, ChessRuleErrorCode error) const
    {
        rejectLeaves(result, depth, error);
        for (const auto& [action, child] : children) child.reject(result, depth, error);
    }
};

struct PendingBattle
{
    PreparedChessBattle prepared;
    const std::vector<std::size_t>& indices;
};

void prepare(const Node& node, int depth, const ChessGameSession& session,
    SearchResult& result, std::vector<PendingBattle>& pending)
{
    if (!node.indices.empty())
    {
        const auto error = session.validateAction({ChessActionType::StartBattle});
        if (error == ChessRuleErrorCode::None)
            pending.push_back({*session.state().preparedBattle, node.indices});
        else
        {
            node.rejectLeaves(result, depth, error);
            const auto& battle = session.state().preparedBattle;
            if (battle && battle->chosenMapId < 0)
                for (const auto index : node.indices) result.trials[index].map_candidates = battle->mapCandidates;
        }
    }
    for (const auto& [action, child] : node.children)
    {
        ChessSessionPreview branch(session);
        ++result.evaluated_actions;
        const auto applied = branch.apply(action);
        if (applied.accepted) prepare(child, depth + 1, branch.session(), result, pending);
        else child.reject(result, depth, applied.error);
    }
}

Trial simulate(const PreparedChessBattle& prepared, const ChessGameContent& content)
{
    // Use the real combat loop, but discard presentation, replay evidence and rewards.
    auto creation = Battle::BattleRuntimeSession::createInitialized(
        BattleSetupFactory::build(prepared, content, kChessBattleFrameLimit));
    const auto& end = creation.session.runtime().result;
    Battle::BattlePresentationFrame frame;
    while (!end.ended) frame = creation.session.runFrame(std::move(frame));
    Trial trial;
    trial.outcome = battleOutcomeId(end.outcome);
    trial.end_frame = end.endedFrame;
    for (const auto& unit : creation.session.runtimeUnits())
    {
        if (!unit.alive || unit.cloneSourceUnitId >= 0) continue;
        if (unit.team == 0) ++trial.allies_alive;
        else ++trial.enemies_alive;
    }
    return trial;
}
}

std::string handleBattleSearch(const ChessGameSession& session, const RequestDto& request)
{
    using namespace SearchDetail;
    const Prefix prefix{session.journal().decisions().size(),
        chessEvidenceHashHex(session.journal().evidenceHash()),
        chessSha256Hex(chessStateHash(session.state(), session.random()))};
    if (request.method == "search_prefix") return response(request.id, true, writeJson(prefix));

    const auto params = readJson<SearchParams>(request.params.str);
    if (!params || params->branches.empty() || params->branches.size() > 4096
        || params->jobs < 1 || params->jobs > 64)
        return response(request.id, false, {}, "invalid_params", "試算需要一至四千零九十六組操作及一至六十四個工作執行緒");
    if (params->prefix != prefix)
        return response(request.id, false, {}, "stale_prefix", "棋局或重播前綴已變更，請重新取得 search_prefix");

    SearchResult result;
    result.prefix = prefix;
    result.trials.resize(params->branches.size());
    Node root;
    for (std::size_t i = 0; i < params->branches.size(); ++i)
    {
        const auto& branch = params->branches[i];
        if (branch.size() > 64)
            return response(request.id, false, {}, "invalid_params", "每組試算最多六十四筆操作");
        auto* node = &root;
        for (const auto& json : branch)
        {
            std::string error;
            const auto action = parseChessActionJson(json.str, error);
            if (!action) return response(request.id, false, {}, "invalid_action", error);
            if (!supportsPreview(action->type, true))
                return response(request.id, false, {}, "unsupported_search_action", "試算僅接受獎勵、購買棋子與經驗、部署、裝備、備戰、選圖及站位操作");
            node = &node->children[*action];
            ++result.requested_actions;
        }
        node->indices.push_back(i);
    }

    std::vector<PendingBattle> pending;
    prepare(root, 0, session, result, pending);
    result.simulated_battles = pending.size();
    std::vector<Trial> trials(pending.size());
    if (params->jobs == 1 || pending.size() < 2)
    {
        for (std::size_t i = 0; i < pending.size(); ++i)
            trials[i] = simulate(pending[i].prepared, session.content());
    }
    else
    {
        const auto error = runTournamentTasks(trials, params->jobs,
            [&](std::size_t i, std::string&) { return std::optional(simulate(pending[i].prepared, session.content())); },
            [](std::size_t, const Trial&) {});
        if (!error.empty()) return response(request.id, false, {}, "simulation_failed", error);
    }
    for (std::size_t i = 0; i < pending.size(); ++i)
        for (const auto index : pending[i].indices) result.trials[index] = trials[i];
    return response(request.id, true, writeJson(result));
}
}
