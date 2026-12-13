#include "SubMapData.h"
#include "Utf8Path.h"

#include <catch2/catch_test_macros.hpp>
#include <zip.h>

#include <chrono>
#include <fstream>
#include <format>

namespace
{
class SceneFiles
{
public:
    SceneFiles()
        : root(std::filesystem::temp_directory_path() / std::format(
              "kys-submap-test-{}", std::chrono::steady_clock::now().time_since_epoch().count()))
    {
        std::filesystem::create_directories(root / "save");
        std::filesystem::create_directories(root / "config");
    }

    ~SceneFiles() { std::filesystem::remove_all(root); }

    void submapsYaml(int mapCount = 2, bool nonContiguous = false)
    {
        std::ofstream out(root / "config" / "chess_submaps.yaml", std::ios::binary | std::ios::trunc);
        REQUIRE(out.good());
        out << "場景列表:\n";
        for (int id = 0; id < mapCount; ++id)
        {
            const int writtenId = (nonContiguous && id == 1) ? 3 : id;
            out << std::format("  - 場景ID: {}\n", writtenId);
            out << std::format("    名稱: \"場景{}\"\n", id);
            out << std::format("    出門音樂: {}\n", id * 100 + 2);
            out << std::format("    進門音樂: {}\n", id * 100 + 3);
            out << std::format("    跳轉場景: {}\n", id * 100 + 4);
            out << std::format("    進入條件: {}\n", id * 100 + 5);
            out << std::format("    外景入口: [{}, {}, {}, {}]\n",
                id * 100 + 6, id * 100 + 7, id * 100 + 8, id * 100 + 9);
            out << std::format("    入口: [{}, {}]\n", id * 100 + 10, id * 100 + 11);
            out << std::format("    出口X: [{}, {}, {}]\n",
                id * 100 + 12, id * 100 + 13, id * 100 + 14);
            out << std::format("    出口Y: [{}, {}, {}]\n",
                id * 100 + 15, id * 100 + 16, id * 100 + 17);
            out << std::format("    跳轉: [{}, {}]\n", id * 100 + 18, id * 100 + 19);
            out << std::format("    跳轉返還: [{}, {}]\n", id * 100 + 20, id * 100 + 21);
        }
        REQUIRE(out.good());
    }

    void archive(const std::string& name, const std::vector<MAP_INT>& data, bool zipped)
    {
        const auto filename = root / "save" / name;
        const auto bytes = data.size() * sizeof(MAP_INT);
        if (zipped)
        {
            auto* zip = zip_open(KysChess::pathToUtf8(filename).append(".zip").c_str(), ZIP_CREATE | ZIP_TRUNCATE, nullptr);
            REQUIRE(zip);
            auto* source = zip_source_buffer(zip, data.data(), bytes, 0);
            REQUIRE(source);
            REQUIRE(zip_file_add(zip, name.c_str(), source, ZIP_FL_OVERWRITE) >= 0);
            REQUIRE(zip_close(zip) == 0);
        }
        else
        {
            std::ofstream file(filename, std::ios::binary);
            file.write(reinterpret_cast<const char*>(data.data()), bytes);
            REQUIRE(file.good());
        }
    }

    void archives(bool zipped)
    {
        constexpr int layerSize = SUBMAP_COORD_COUNT * SUBMAP_COORD_COUNT;
        std::vector<MAP_INT> layers(2 * SUBMAP_LAYER_COUNT * layerSize);
        for (int map = 0; map < 2; ++map)
        {
            for (int layer = 0; layer < SUBMAP_LAYER_COUNT; ++layer)
            {
                layers[(map * SUBMAP_LAYER_COUNT + layer) * layerSize + 17 + 23 * SUBMAP_COORD_COUNT] = map * 100 + layer;
            }
        }
        archive("allsin.grp", layers, zipped);
        std::vector<MAP_INT> events(2 * SUBMAP_EVENT_COUNT * 11);
        for (int map = 0; map < 2; ++map)
        {
            for (int field = 0; field < 11; ++field)
            {
                events[(map * SUBMAP_EVENT_COUNT + 7) * 11 + field] = map * 100 + field;
            }
        }
        archive("alldef.grp", events, zipped);
    }

    std::filesystem::path root;
};
}

TEST_CASE("scene reader preserves YAML fields and binary archive offsets", "[scene][data]")
{
    SceneFiles files;
    files.submapsYaml();
    bool zipped{};
    SECTION("raw archives") { zipped = false; }
    SECTION("ZIP archives") { zipped = true; }
    files.archives(zipped);

    auto loaded = loadSubMapData(files.root);
    REQUIRE(loaded.has_value());
    REQUIRE(loaded->size() == 2);
    for (int id = 0; id < 2; ++id)
    {
        auto& map = loaded->at(id);
        CHECK(map.ID == id);
        CHECK(map.Name == std::format("場景{}", id));
        CHECK(map.ExitMusic == id * 100 + 2);
        CHECK(map.EntranceMusic == id * 100 + 3);
        CHECK(map.JumpSubMap == id * 100 + 4);
        CHECK(map.EntranceCondition == id * 100 + 5);
        CHECK(map.MainEntranceX1 == id * 100 + 6);
        CHECK(map.MainEntranceY1 == id * 100 + 7);
        CHECK(map.MainEntranceX2 == id * 100 + 8);
        CHECK(map.MainEntranceY2 == id * 100 + 9);
        CHECK(map.EntranceX == id * 100 + 10);
        CHECK(map.EntranceY == id * 100 + 11);
        for (int index = 0; index < 3; ++index)
        {
            CHECK(map.ExitX[index] == id * 100 + 12 + index);
            CHECK(map.ExitY[index] == id * 100 + 15 + index);
        }
        CHECK(map.JumpX == id * 100 + 18);
        CHECK(map.JumpY == id * 100 + 19);
        CHECK(map.JumpReturnX == id * 100 + 20);
        CHECK(map.JumpReturnY == id * 100 + 21);
        for (int layer = 0; layer < SUBMAP_LAYER_COUNT; ++layer)
        {
            CHECK(map.LayerData(layer, 17, 23) == id * 100 + layer);
        }
        const auto* event = map.Event(7);
        CHECK(event->CannotWalk == id * 100);
        CHECK(event->Event1 == id * 100 + 2);
        CHECK(event->CurrentPic == id * 100 + 5);
        CHECK(event->X() == id * 100 + 9);
        CHECK(event->Y() == id * 100 + 10);
    }
}

TEST_CASE("scene reader rejects missing and incomplete data", "[scene][data]")
{
    SceneFiles files;
    SECTION("missing config")
    {
        CHECK_FALSE(loadSubMapData(files.root));
    }
    SECTION("empty scene list")
    {
        files.submapsYaml(0);
        CHECK_FALSE(loadSubMapData(files.root));
    }
    SECTION("missing archives")
    {
        files.submapsYaml();
        CHECK_FALSE(loadSubMapData(files.root));
    }
    SECTION("truncated archive")
    {
        files.submapsYaml();
        files.archives(true);
        files.archive("alldef.grp", {1, 2, 3}, true);
        CHECK_FALSE(loadSubMapData(files.root));
    }
    SECTION("noncontiguous scene IDs")
    {
        files.submapsYaml(2, true);
        files.archives(true);
        CHECK_FALSE(loadSubMapData(files.root));
    }
}
