#ifndef KYS_SRC_CHESS_APPLICATION_SESSION_HOST_H
#define KYS_SRC_CHESS_APPLICATION_SESSION_HOST_H

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include "ChessSessionTypes.h"

namespace KysChess
{

struct BalanceConfig;
class ChessGameSession;
class ChessGameContent;
class ChessContentPreparation;
struct ChessSessionCheckpoint;
enum class ChessCheckpointError;
enum class Difficulty : std::uint8_t;

class ChessApplicationSessionHost
{
public:
    static ChessApplicationSessionHost& instance();
    ChessGameSession& session();
    void reset(Difficulty difficulty, std::optional<ChessTalentId> talent = std::nullopt);
    ChessContentPreparation prepareContent(Difficulty difficulty, std::string& detail) const;
    void cacheContent(ChessGameContent content);
    bool hasContentFor(Difficulty difficulty) const;
    std::shared_ptr<const BalanceConfig> balanceFor(Difficulty difficulty, std::string& detail);
    std::shared_ptr<const ChessGameContent> contentFor(Difficulty difficulty);
    static std::optional<Difficulty> checkpointDifficulty(const ChessSessionCheckpoint& checkpoint);
    ChessCheckpointError prepareRestore(
        const ChessSessionCheckpoint& checkpoint,
        std::unique_ptr<ChessGameSession>& replacement);
    void commitRestore(std::unique_ptr<ChessGameSession> replacement);

private:
    ChessApplicationSessionHost();
    ~ChessApplicationSessionHost();

    ChessApplicationSessionHost(const ChessApplicationSessionHost&) = delete;
    ChessApplicationSessionHost& operator=(const ChessApplicationSessionHost&) = delete;

    ChessGameSession* session_ = nullptr;
    std::array<std::shared_ptr<const BalanceConfig>, 3> balanceByDifficulty_;
    std::array<std::shared_ptr<const ChessGameContent>, 3> contentByDifficulty_;
};

ChessGameSession& applicationChessSession();
void resetApplicationChessSession(Difficulty difficulty, std::optional<ChessTalentId> talent = std::nullopt);

}

#endif // KYS_SRC_CHESS_APPLICATION_SESSION_HOST_H
