#include "ChessApplicationSessionHost.h"

#include "ChessContentLoader.h"
#include "ChessGameSession.h"
#include "GameUtil.h"
#include "Utf8Path.h"
#include "ChessSessionCheckpoint.h"

#include <chrono>
#include <optional>
#include <stdexcept>

namespace KysChess
{
std::optional<Difficulty> ChessApplicationSessionHost::checkpointDifficulty(const ChessSessionCheckpoint& checkpoint)
{
    switch (checkpoint.state.difficulty)
    {
    case Difficulty::Easy:
    case Difficulty::Normal:
    case Difficulty::Hard:
        return checkpoint.state.difficulty;
    }
    return std::nullopt;
}

namespace
{
std::size_t difficultyIndex(Difficulty difficulty)
{
    switch (difficulty)
    {
    case Difficulty::Easy: return 0;
    case Difficulty::Normal: return 1;
    case Difficulty::Hard: return 2;
    }
    throw std::invalid_argument("難度識別碼無效");
}

ChessContentLoadOptions applicationLoadOptions(Difficulty difficulty, std::string& detail)
{
    const auto roots = chessContentRootsForDataRoot(KysChess::pathFromUtf8(GameUtil::PATH()));
    ChessContentLoadOptions options;
    options.dataRoot = roots.dataRoot;
    options.configRoot = roots.configRoot;
    options.difficulty = difficulty;
    options.diagnostics = [&detail](const ChessDiagnostic& diagnostic) {
        if (diagnostic.severity == ChessDiagnosticSeverity::Error && detail.empty())
            detail = "【" + diagnostic.source + "】" + diagnostic.message;
        LOG("[{}] {}\n", diagnostic.source, diagnostic.message);
    };
    return options;
}

std::shared_ptr<const BalanceConfig> loadApplicationBalance(Difficulty difficulty, std::string& detail)
{
    auto balance = ChessContentLoader::loadBalance(applicationLoadOptions(difficulty, detail));
    if (!balance)
    {
        return nullptr;
    }
    return std::make_shared<const BalanceConfig>(std::move(*balance));
}
}

ChessApplicationSessionHost::ChessApplicationSessionHost() = default;

ChessApplicationSessionHost::~ChessApplicationSessionHost()
{
    delete session_;
}

ChessApplicationSessionHost& ChessApplicationSessionHost::instance()
{
    static ChessApplicationSessionHost host;
    return host;
}

ChessGameSession& ChessApplicationSessionHost::session()
{
    if (!session_)
    {
        reset(Difficulty::Easy);
    }
    return *session_;
}

void ChessApplicationSessionHost::reset(Difficulty difficulty, std::optional<ChessTalentId> talent)
{
    const auto rootSeed = static_cast<std::uint64_t>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
    auto replacement = std::make_unique<ChessGameSession>(
        contentFor(difficulty),
        rootSeed, ChessSessionOptions{.talent = talent});
    commitRestore(std::move(replacement));
}

ChessCheckpointError ChessApplicationSessionHost::prepareRestore(
    const ChessSessionCheckpoint& checkpoint,
    std::unique_ptr<ChessGameSession>& replacement)
{
    replacement.reset();
    const auto difficulty = checkpointDifficulty(checkpoint);
    if (!difficulty)
    {
        return ChessCheckpointError::UnrepresentableSnapshot;
    }
    auto candidate = std::make_unique<ChessGameSession>(
        contentFor(*difficulty),
        checkpoint.random.rootSeed,
        checkpoint.state.options);
    const auto error = checkpoint.restore(*candidate);
    if (error != ChessCheckpointError::None)
    {
        return error;
    }
    replacement = std::move(candidate);
    return ChessCheckpointError::None;
}

void ChessApplicationSessionHost::commitRestore(
    std::unique_ptr<ChessGameSession> replacement)
{
    if (session_)
    {
        session_->replaceWith(std::move(*replacement));
    }
    else
    {
        session_ = replacement.release();
    }
}

ChessContentPreparation ChessApplicationSessionHost::prepareContent(Difficulty difficulty, std::string& detail) const
{
    auto options = applicationLoadOptions(difficulty, detail);
    options.preloadedBalance = balanceByDifficulty_[difficultyIndex(difficulty)];
    return ChessContentPreparation(std::move(options));
}

void ChessApplicationSessionHost::cacheContent(ChessGameContent content)
{
    const auto index = difficultyIndex(content.difficulty());
    contentByDifficulty_[index] = std::make_shared<const ChessGameContent>(std::move(content));
    balanceByDifficulty_[index].reset();
}

bool ChessApplicationSessionHost::hasContentFor(Difficulty difficulty) const
{
    return contentByDifficulty_[difficultyIndex(difficulty)] != nullptr;
}

std::shared_ptr<const BalanceConfig> ChessApplicationSessionHost::balanceFor(Difficulty difficulty, std::string& detail)
{
    const auto index = difficultyIndex(difficulty);
    if (const auto& content = contentByDifficulty_[index])
    {
        return std::shared_ptr<const BalanceConfig>(content, &content->balance());
    }
    auto& balance = balanceByDifficulty_[index];
    if (!balance)
    {
        balance = loadApplicationBalance(difficulty, detail);
    }
    return balance;
}

std::shared_ptr<const ChessGameContent> ChessApplicationSessionHost::contentFor(
    Difficulty difficulty)
{
    const auto index = difficultyIndex(difficulty);
    auto& content = contentByDifficulty_[index];
    if (!content)
    {
        std::string detail;
        auto options = applicationLoadOptions(difficulty, detail);
        options.preloadedBalance = balanceByDifficulty_[index];
        auto loaded = ChessContentLoader::load(options);
        if (!loaded) throw std::runtime_error(detail.empty() ? "無法載入自走棋規則內容" : detail);
        cacheContent(std::move(*loaded));
    }
    return content;
}

ChessGameSession& applicationChessSession()
{
    return ChessApplicationSessionHost::instance().session();
}

void resetApplicationChessSession(Difficulty difficulty, std::optional<ChessTalentId> talent)
{
    ChessApplicationSessionHost::instance().reset(difficulty, talent);
}

}
