#ifndef KYS_SRC_BATTLE_BATTLE_RESCUE_REPOSITION_SYSTEM_H
#define KYS_SRC_BATTLE_BATTLE_RESCUE_REPOSITION_SYSTEM_H

#include "../Point.h"

#include <memory_resource>
#include <optional>
#include <vector>

namespace KysChess::Battle
{

enum class BattleRescuePullMode
{
    Protect,
    Pull,
};

class BattleRuntimeUnits;

struct BattleRescueCellSnapshot
{
    int x = 0;
    int y = 0;
    bool walkable = false;
    bool occupied = false;
    int occupantUnitId = -1;
    Pointf position;
};

struct BattleRescueTeleportDelta
{
    int unitId{};
    int pullerUnitId{};
    Point destinationCell;
    Pointf destinationPosition;
};

class BattleRescueRepositionSystem
{
public:
    BattleRescueRepositionSystem() = default;
    explicit BattleRescueRepositionSystem(std::vector<BattleRescueCellSnapshot> cells);

    std::optional<BattleRescueTeleportDelta> destination(
        const BattleRuntimeUnits& units, int pulledUnitId, BattleRescuePullMode mode,
        int casterId, std::pmr::memory_resource* memory = std::pmr::get_default_resource());

private:
    struct SearchSpace;

    struct TerrainCell
    {
        int snapshotIndex = -1;
        int component{};
    };

    void prepareTerrain(std::pmr::memory_resource* memory);
    int cellIndex(Point cell) const;

    std::vector<BattleRescueCellSnapshot> cells_;
    std::vector<TerrainCell> terrain_;
    int minX_{};
    int minY_{};
    int width_{};
    int height_{};
    int componentCount_{};
};

}  // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_RESCUE_REPOSITION_SYSTEM_H
