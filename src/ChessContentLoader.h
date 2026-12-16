#ifndef KYS_SRC_CHESS_CONTENT_LOADER_H
#define KYS_SRC_CHESS_CONTENT_LOADER_H

#include "ChessDiagnostics.h"
#include "ChessGameContentData.h"
#include "ChineseConverter.h"
#include "ChessGameContent.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace KysChess
{

struct ChessContentLoadOptions
{
    std::filesystem::path dataRoot;
    std::filesystem::path configRoot;
    Difficulty difficulty = Difficulty::Easy;
    ChessDiagnosticSink diagnostics;
    std::shared_ptr<const BalanceConfig> preloadedBalance;
};

struct ChessContentRoots
{
    std::filesystem::path dataRoot;
    std::filesystem::path configRoot;
};

// Each step runs synchronously. A UI caller can yield between steps, while
// headless callers drain the same sequence without an event loop.
class ChessContentPreparation
{
public:
    explicit ChessContentPreparation(ChessContentLoadOptions options);
    ChessContentPreparation(const ChessContentPreparation&) = delete;
    ChessContentPreparation& operator=(const ChessContentPreparation&) = delete;

    using Step = std::function<bool()>;
    const std::vector<Step>& steps() const & { return steps_; }
    std::optional<ChessGameContent> finish();

private:
    ChessContentLoadOptions options_;
    ChessGameContentData data_;
    ChineseConverter converter_;
    std::vector<Step> steps_;
};

class ChessContentLoader
{
public:
    static std::optional<BalanceConfig> loadBalance(const ChessContentLoadOptions& options);
    static std::optional<ChessGameContent> load(const ChessContentLoadOptions& options);

    static std::vector<std::string> balanceConfigFiles(const ChessContentRoots& roots, Difficulty difficulty);
    static std::vector<std::string> commonPrefetchFiles(const ChessContentRoots& roots);
    static std::vector<std::string> contentFiles(const ChessContentRoots& roots, Difficulty difficulty);
    static std::string difficultyPoolFile(const ChessContentRoots& roots, Difficulty difficulty);
    static std::string subMapFile(const ChessContentRoots& roots);
};

bool loadChessPoolRoleIds(
    const std::filesystem::path& path,
    std::vector<int>& roleIds,
    const ChessDiagnosticSink& diagnostics = {});

bool loadChessNpcRoles(
    const std::filesystem::path& path,
    ChessGameContentData& data,
    const ChessTextConverter& toTraditional,
    const ChessDiagnosticSink& diagnostics = {});

bool validateChessBackboneConversions(
    const ChessGameContent& content,
    const ChessDiagnosticSink& diagnostics = {});

ChessContentRoots chessContentRootsForDataRoot(const std::filesystem::path& dataRoot);
ChessContentRoots discoverChessContentRoots(const std::filesystem::path& executablePath);

#ifdef _WIN32
std::filesystem::path currentExecutablePath();
#endif

}

#endif // KYS_SRC_CHESS_CONTENT_LOADER_H
