#ifndef KYS_SRC_CHESS_BATTLE_MAP_CATALOG_H
#define KYS_SRC_CHESS_BATTLE_MAP_CATALOG_H

#include "ChessGameContent.h"
#include "ChessDiagnostics.h"

#include <filesystem>
#include <vector>

namespace KysChess
{

struct ChessRiversideMap
{
    static constexpr int BattleId = 140;
    static constexpr int BattlefieldId = 140;
    static constexpr int WaterTile = 179;
    static constexpr int BridgeTile = 515;
    static constexpr int FordTile = 516;
    static constexpr int ShorePropTileBase = 1167;

    static void addTo(ChessGameContentData& data);
};

class ChessBattleMapCatalog
{
public:
    static bool load(const std::filesystem::path& configRoot, ChessGameContentData& data,
        const ChessDiagnosticSink& diagnostics = {});
    static std::vector<int> fittingMapIds(
        const ChessGameContent& content,
        int allyCount,
        int enemyCount);
};

}

#endif // KYS_SRC_CHESS_BATTLE_MAP_CATALOG_H
