#include "BattleSceneRenderCommon.h"
#include "Camera.h"
#include "FighterDocument.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>

namespace
{
using namespace KysChess;
struct SheetFile
{
    std::filesystem::path path = std::filesystem::path("tmp") /
        std::format("fighter-marks-{}.json", std::chrono::steady_clock::now().time_since_epoch().count());
    SheetFile()
    {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path) << R"({"scale": 1.125, "poses": [
            {"frames":[0,2],"root":[-3,-4],"feet":[[-4,-2],[15,-16]],"pick":[7,1],"shadow":[-40,-130,90,140]},
            {"frames":[3,4],"root":[-3,-4],"feet":[[-4,-2],[15,-16]],"pick":[7,1],"shadow":[-40,-130,90,140]},
            {"frames":[5,5],"root":[5,8],"feet":[]}
        ]})";
    }
    ~SheetFile() { std::filesystem::remove(path); }
};

TEST_CASE("Saving a dragged foot isolates a single frame and retains adjacent source poses", "[fighter][editor]")
{
    SheetFile file;
    FighterDocument doc(file.path, 6);
    CHECK_FALSE(doc.dirty());
    CHECK_FALSE(doc.canUndo());
    CHECK(doc.range(1) == std::pair{0, 2});
    auto m = doc.marks(1);
    m.feet.back() = {14.5f, -18};
    doc.change(1, m, false);
    CHECK(doc.dirty());
    CHECK(doc.range(1) == std::pair{1, 1});
    CHECK(doc.marks(2) == doc.marks(0));
    CHECK(doc.range(3) == std::pair{3, 4});
    doc.save();
    CHECK_FALSE(doc.dirty());
    CHECK(doc.savedMarks(1) == m);
    const FighterDocument reopened(file.path, 6);
    CHECK(reopened.scale() == 1.125f);
    CHECK(reopened.marks(1) == m);
    CHECK(reopened.marks(3) == doc.marks(3));
    CHECK(reopened.marks(5).feet.empty());
    const auto resolved = reopened.marks(1).resolve(reopened.scale());
    CHECK(resolved.feet[1].x == 17.5f * 1.125f);
    CHECK(resolved.feet[1].y == -14 * 1.125f);
    CHECK(resolved.pick.x == 7);
    CHECK(resolved.shadow.y == -130);
    CHECK(doc.undo() == 1);
    CHECK(doc.dirty());
    CHECK(doc.range(1) == std::pair{0, 2});
    CHECK(doc.redo() == 1);
    CHECK_FALSE(doc.dirty());
}

TEST_CASE("Whole-pose edits respect authored boundaries and undo independently from pack scale", "[fighter][editor]")
{
    SheetFile file;
    FighterDocument doc(file.path, 6);
    auto m = doc.marks(0);
    m.feet.resize(1);
    doc.change(2, m, true);
    CHECK(doc.marks(0) == m);
    CHECK(doc.marks(1) == m);
    CHECK(doc.marks(3) != m);
    doc.resize(1.5f, 5);
    CHECK(doc.undo() == 5);
    CHECK(doc.scale() == 1.125f);
    CHECK(doc.marks(0) == m);
    CHECK(doc.canRedo());
    doc.resize(1.25f, 3);
    CHECK_FALSE(doc.canRedo());
    doc.save();
    const FighterDocument reopened(file.path, 6);
    CHECK(reopened.range(1) == std::pair{0, 2});
    CHECK(reopened.scale() == 1.25f);
    CHECK(reopened.marks(3).feet.size() == 2);
    CHECK(reopened.marks(5).resolve(reopened.scale()).footCount == 0);
}

TEST_CASE("Editor rejects malformed contacts, incomplete sheets and conflicting writes", "[fighter][editor]")
{
    SheetFile file;
    CHECK_THROWS(FighterDocument(file.path, 5));
    CHECK_THROWS(FighterDocument(file.path, 7));
    FighterDocument doc(file.path, 6);
    auto bad = doc.marks(0);
    bad.feet[1].x = bad.feet[0].x;
    CHECK_THROWS_AS(doc.change(0, bad, false), std::invalid_argument);
    bad.feet[1] = {12, 2};
    CHECK_FALSE(bad.valid());
    bad.feet[1] = {12, -141};
    CHECK_FALSE(bad.valid());
    bad.feet.clear();
    bad.shadow.w = -1;
    CHECK_FALSE(bad.valid());
    CHECK_THROWS(doc.resize(0, 1));
    CHECK_FALSE(doc.canUndo());
    doc.resize(1, 2);
    std::ofstream(file.path) << "edited externally";
    CHECK_THROWS(doc.save());
    CHECK(doc.dirty());
    std::string line;
    std::getline(std::ifstream(file.path), line);
    CHECK(line == "edited externally");
}

TEST_CASE("Direct edits round trip between the billboard and the canvas in both views", "[fighter][editor]")
{
    BattleFighterView view;
    SDL_Texture texture{};
    texture.w = 512;
    texture.h = 512;
    const Pointf center{1900, 2100};
    const Pointf actor = center + Pointf{78, -30};
    for (float theta : {-.52f, 0.f, .785f, 1.72f, 3.14f})
    {
        const auto eye = center + Pointf{380 * std::cos(theta), 380 * std::sin(theta), 182};
        const Camera camera(eye, center, 1280, 720, 60, 8);
        const BattlePaperSilhouetteCaster caster{
            .texture = &texture, .srcRect = {20, 0, 110, 224}, .anchor = actor, .paperRight = camera.right(),
            .left = -27, .right = 28, .top = 112, .bottom = 0};
        view.paper(camera, actor, {}, caster);
        CHECK_FALSE(view.shadow.empty());
        for (const auto local : {UiPoint{-42, -125}, UiPoint{0, 0}, UiPoint{15, -24}, UiPoint{56, 20}})
        {
            const auto actual = camera.project(actor + camera.right() * local.x - Pointf{0, 0, local.y});
            CHECK(view.project(local).distanceTo({actual.x, actual.y}) < .002f);
            CHECK(view.unproject({actual.x, actual.y}).distanceTo(local) < .002f);
        }
    }
    const BattleSilhouetteCaster classic{
        .texture = &texture, .srcRect = {0, 0, 96, 216}, .footX = 610, .footY = 365,
        .dx = 22, .dy = 108, .scaledW = 48, .scaledH = 108};
    view.classic({640, 360}, {2, 1.5f}, {0, 0, 1280, 720}, 1280, 720, {}, classic);
    CHECK(view.project({15, -24}) == UiPoint{670, 324});
    CHECK(view.unproject({670, 324}) == UiPoint{15, -24});
    CHECK_FALSE(view.shadow.empty());
}
}
