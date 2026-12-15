#include "SubMapData.h"
#include "ChessSessionCheckpoint.h"
#include "ChessSubSceneCatalog.h"
#include "Scene.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <format>
#include <fstream>

namespace
{
class SceneFiles
{
public:
    SceneFiles()
        : root(std::filesystem::temp_directory_path() / std::format(
              "kys-submap-test-{}", std::chrono::steady_clock::now().time_since_epoch().count()))
    {
        std::filesystem::create_directories(root / "config");
    }

    ~SceneFiles() { std::filesystem::remove_all(root); }

    void write(int id = 53, int width = 64, std::string extraEvent = {})
    {
        std::ofstream out(root / "config" / "chess_submaps.yaml", std::ios::binary);
        REQUIRE(out.good());
        out << std::format("場景列表:\n  - 場景ID: {}\n    名稱: 測試地圖\n", id);
        const auto grid = [&](const char* name, int marker) {
            out << "    " << name << ": |\n";
            for (int y = 0; y < 64; ++y)
            {
                out << "      ";
                for (int x = 0; x < width; ++x)
                    out << (x == 17 && y == 23 ? marker : 0) << ' ';
                out << '\n';
            }
        };
        grid("地面", 35);
        grid("建築", 1233);
        grid("建築高度", 7);
        out << "    裝飾:\n"
            << "      - {座標: [18, 24], 圖塊: 2441, 高度: 13}\n"
            << "    事件:\n"
            << "      - {事件ID: 7, 座標: [17, 23], 圖塊: 1233, 阻擋: true, 互動: 36}\n"
            << "      - {事件ID: 0, 座標: [2, 4], 踏入: 600}\n";
        if (!extraEvent.empty()) out << "      - " << extraEvent << '\n';
        REQUIRE(out.good());
    }

    std::filesystem::path root;
};
}

TEST_CASE("Walking preserves fractional ticks and drops time spent paused", "[scene][walk]")
{
    SceneWalkTimer timer;
    int steps = 0;
    for (int tick = 0; tick < 60; ++tick)
        steps += timer.takeStep(tick * 1000.0 / 60, 21);
    CHECK(steps == 47);
    CHECK(timer.takeStep(5000, 21));
    CHECK_FALSE(timer.takeStep(5017, 21));
    CHECK(timer.takeStep(5021, 21));
}

TEST_CASE("Leigu loads tile IDs, heights and sparse events directly from YAML", "[scene][data]")
{
    SceneFiles files;
    files.write();
    const auto map = loadSubMapData(files.root);
    REQUIRE(map);
    CHECK(map->id == 53);
    CHECK(map->name == "測試地圖");
    const auto index = SubMapInfo::index(17, 23);
    CHECK(map->ground[index] == 70);
    CHECK(map->buildings[index] == 2466);
    CHECK(map->buildingHeight(17, 23) == 7);
    CHECK(map->buildingHeight(23, 17) == 0);
    CHECK(map->decorations[SubMapInfo::index(18, 24)] == 4882);
    CHECK(map->decorationHeights[SubMapInfo::index(18, 24)] == 13);
    CHECK(map->decorations[index] == 0);
    REQUIRE(map->events.size() == 2);
    const auto* cabinet = map->eventAt(17, 23);
    REQUIRE(cabinet);
    CHECK(cabinet->id == 7);
    CHECK(cabinet->blocked);
    CHECK(cabinet->interact == 36);
    CHECK(cabinet->sprite == KysChess::resolveSubMapEventBiomeKitSprite(53, 1233));
    const auto* trigger = map->eventAt(2, 4);
    REQUIRE(trigger);
    CHECK(trigger->stepOn == 600);
    CHECK_FALSE(trigger->blocked);
    CHECK_FALSE(trigger->sprite.valid());
    CHECK_FALSE(map->eventAt(23, 17));
}

TEST_CASE("Leigu rejects incomplete grids and ambiguous or unsupported events", "[scene][data]")
{
    SceneFiles files;
    SECTION("missing config") {}
    SECTION("wrong map") { files.write(2); }
    SECTION("short row") { files.write(53, 63); }
    SECTION("long row") { files.write(53, 65); }
    SECTION("duplicate event ID") { files.write(53, 64, "{事件ID: 0, 座標: [3, 4]}"); }
    SECTION("duplicate position") { files.write(53, 64, "{事件ID: 2, 座標: [2, 4]}"); }
    SECTION("invalid position") { files.write(53, 64, "{事件ID: 2, 座標: [64, 4]}"); }
    SECTION("unmapped sprite") { files.write(53, 64, "{事件ID: 2, 座標: [3, 4], 圖塊: 999}"); }
    CHECK_FALSE(loadSubMapData(files.root));
}

TEST_CASE("Hub saves retain valid positions and recover obsolete world locations", "[scene][data]")
{
    using namespace KysChess;
    for (const int id : {-1, 0, 52, 54, 105, 1008})
    {
        ChessSaveSceneState scene{id, 5, 6, Towards_LeftUp, std::set<int>{7}};
        normalizeChessHubState(scene);
        CHECK(scene.inSubMap == 53);
        CHECK(scene.subMapX == 21);
        CHECK(scene.subMapY == 54);
        CHECK(scene.faceTowards == Towards_RightDown);
        REQUIRE(scene.favoriteRoleIds);
        CHECK(scene.favoriteRoleIds->contains(7));
    }
    for (const int id : {53, 1001, 1002, 1003, 1004, 1005, 1006, 1007})
    {
        ChessSaveSceneState scene{id, 31, 32, Towards_LeftDown};
        normalizeChessHubState(scene);
        CHECK(scene.inSubMap == id);
        CHECK(scene.subMapX == 31);
        CHECK(scene.subMapY == 32);
        CHECK(scene.faceTowards == Towards_LeftDown);
    }
    ChessSaveSceneState malformed{1001, -1, 90, Towards_None};
    normalizeChessHubState(malformed);
    CHECK(malformed.subMapX == findChessHubScene(1001)->spawnPos.x);
    CHECK(malformed.subMapY == findChessHubScene(1001)->spawnPos.y);
    CHECK(malformed.faceTowards == Towards_RightDown);
}

TEST_CASE("Opening courtyard plan collects terrain and event sprites directly from SubMapInfo", "[scene][data]")
{
    SceneFiles files;
    files.write();
    const auto map = loadSubMapData(files.root);
    REQUIRE(map);

    const auto plan = KysChess::resolveSubMapBiomeKit(
        map->id, map->ground, map->buildings, map->decorations);
    REQUIRE(plan);

    const auto sprites = collectSubMapSprites(*plan, &*map);
    CHECK_FALSE(sprites.empty());
    const auto expectedEvent = KysChess::resolveSubMapEventBiomeKitSprite(53, 1233);
    REQUIRE(expectedEvent.valid());
    REQUIRE(sprites.contains(expectedEvent.pack));
    CHECK(sprites.at(expectedEvent.pack).contains(expectedEvent.spriteId));
}
