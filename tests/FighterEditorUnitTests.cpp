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

TEST_CASE("Shared fighter art resolves to one editor entry", "[fighter][editor]")
{
    SheetFile file;
    std::ofstream(file.path) << R"({"aliases":{"9":21,"37":21}})";
    CHECK(readFighterAliases(file.path) == std::map<int, int>{{9, 21}, {37, 21}});
}

TEST_CASE("Repeated fighter moves edit, undo and save one set of marks across both facings", "[fighter][editor]")
{
    SheetFile file;
    std::ofstream(file.path) << R"({"scale":1, "repeatAfter":8, "poses":[
        {"frames":[0,1],"root":[1,2],"feet":[[-7,1],[9,-3]]},
        {"frames":[2,3],"root":[2,3],"feet":[]}
    ]})";
    const auto pairs = pairedFighterFrames({true, true, true, true, false, false, false, false, true, true, true, true});
    FighterDocument doc(file.path, 16, pairs);
    CHECK(doc.range(13) == std::pair{12, 13});
    auto left = doc.marks(13);
    left.feet[1].x = -15;
    doc.change(13, left, true);
    REQUIRE(doc.edits().size() == 1);
    for (int i : {0, 1, 8, 9})
    {
        CHECK(doc.marks(i) == mirrorFighterPose(left));
        CHECK(doc.marks(i + 4) == left);
    }
    CHECK(doc.undo() == 13);
    CHECK_FALSE(doc.dirty());
    CHECK(doc.redo() == 13);
    auto right = doc.marks(1);
    right.pick = {14, 0};
    doc.change(1, right, false);
    CHECK(doc.marks(13).pick.x == -14);
    CHECK(doc.marks(12) == left);
    doc.save();
    const FighterDocument reopened(file.path, 16, pairs);
    for (int i = 0; i < 16; ++i) CHECK(reopened.marks(i) == doc.marks(i));
    CHECK(doc.undo() == 1);
    CHECK(doc.marks(13) == left);
    CHECK(doc.redo() == 1);
    CHECK_FALSE(doc.dirty());
    CHECK_THROWS(FighterDocument(file.path, 12));
    CHECK_THROWS(FighterDocument(file.path, 16, pairedFighterFrames(std::vector<bool>(8, true))));
}

TEST_CASE("A drag on either facing saves one source and undoes both sides together", "[fighter][editor]")
{
    SheetFile file;
    const auto pairs = pairedFighterFrames({true, true, true, true, true, true});
    FighterDocument doc(file.path, 12, pairs);
    auto left = doc.marks(7);
    CHECK(left.root.x == 3);
    CHECK(left.feet[0].x == 4);
    CHECK(left.feet[1].x == -15);
    CHECK(left.pick.x == -7);
    CHECK(left.shadow.x == -50);
    CHECK(doc.range(7) == std::pair{6, 8});
    left.feet[1] = {-18, -15};
    left.pick = {0, 1};
    doc.change(7, left, true);
    REQUIRE(doc.edits().size() == 1);
    CHECK(doc.marks(0).feet[1].x == 18);
    CHECK(doc.marks(2).feet[1].y == -15);
    CHECK(doc.marks(6) == left);
    CHECK(doc.marks(9) != left);
    CHECK(doc.undo() == 7);
    CHECK_FALSE(doc.dirty());
    CHECK(doc.redo() == 7);
    auto right = doc.marks(1);
    right.root.x = 4;
    doc.change(1, right, false);
    CHECK(doc.marks(7).root.x == -4);
    CHECK(doc.marks(8) == left);
    CHECK(doc.undo() == 1);
    CHECK(doc.marks(7) == left);
    doc.redo();
    doc.save();
    const FighterDocument reopened(file.path, 12, pairs);
    CHECK(reopened.marks(7) == mirrorFighterPose(right));
    CHECK(reopened.marks(1) == right);
    CHECK(reopened.marks(8) == left);
    CHECK(reopened.marks(11).feet.empty());
    CHECK_NOTHROW(FighterDocument(file.path, 6));
    CHECK_THROWS(FighterDocument(file.path, 8, pairedFighterFrames({true, true, true, true})));
}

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

TEST_CASE("The editable history walks held poses, frame changes and pack scale one step at a time", "[fighter][editor]")
{
    SheetFile file;
    FighterDocument doc(file.path, 6);
    const auto original = doc.marks(1);
    auto next = original;
    next.feet[1].y -= 2;
    doc.change(1, next, true);
    doc.change(1, next, false);
    doc.resize(doc.scale(), 2);
    REQUIRE(doc.edits().size() == 1);
    const auto& first = doc.edits().front();
    CHECK(first.index == 1);
    CHECK(first.first == 0);
    CHECK(first.last == 2);
    CHECK(first.before == original);
    CHECK(first.after == next);
    CHECK(doc.cursor() == 1);
    doc.save();
    CHECK(doc.savedCursor() == 1);
    doc.resize(1.5f, 4);
    auto picked = doc.marks(5);
    picked.pick = {7, -50};
    doc.change(5, picked, false);
    CHECK(doc.undo() == 5);
    CHECK(doc.marks(5).pick == UiPoint{});
    CHECK(doc.undo() == 4);
    CHECK_FALSE(doc.dirty());
    CHECK(doc.undo() == 1);
    CHECK(doc.marks(2) == original);
    CHECK(doc.dirty());
    CHECK(doc.redo() == 1);
    CHECK(doc.redo() == 4);
    CHECK(doc.redo() == 5);
    CHECK(doc.marks(5) == picked);
    CHECK(doc.jump(0) == 1);
    CHECK(doc.marks(1) == original);
    CHECK(doc.jump(3) == 5);
    CHECK(doc.marks(1) == next);
    CHECK(doc.scale() == 1.5f);
    CHECK(doc.jump(0) == 1);
    doc.resize(1.1f, 3);
    CHECK_FALSE(doc.savedCursor().has_value());
    CHECK_FALSE(doc.canRedo());
    CHECK(doc.edits().size() == 1);
    CHECK(doc.savedMarks(1) == next);
    CHECK(doc.dirty());
}

TEST_CASE("The oldest recorded step advances when the history fills", "[fighter][editor]")
{
    SheetFile file;
    FighterDocument doc(file.path, 6);
    for (int i = 1; i <= FighterDocument::HistoryLimit + 4; ++i)
    {
        auto m = doc.marks(5);
        m.pick.x = float(i);
        doc.change(5, m, false);
        if (i == 6) doc.save();
    }
    REQUIRE(doc.edits().size() == FighterDocument::HistoryLimit);
    CHECK(doc.cursor() == FighterDocument::HistoryLimit);
    CHECK(doc.savedCursor() == 2);
    doc.jump(0);
    CHECK_FALSE(doc.canUndo());
    CHECK(doc.marks(5).pick.x == 4);
    doc.jump(2);
    CHECK_FALSE(doc.dirty());
    doc.jump(FighterDocument::HistoryLimit);
    CHECK_FALSE(doc.canRedo());
    CHECK(doc.marks(5).pick.x == FighterDocument::HistoryLimit + 4);
}

TEST_CASE("Only the contact burst can move toward a visible edge", "[fighter][battle][vfx]")
{
    FighterPose pose{1};
    std::vector<FighterRun> runs;
    for (int16_t y = 0; y < 92; ++y) runs.push_back({y, 10, 40});
    const Pointf anchor{320, 256, 12};
    const BattleFighterProjection flat;
    const auto approach = [&](float x, float y) {
        return flat.contactOffset(pose, runs, 25, 100, anchor, anchor + Pointf{x, 0, -y}, {1, 0});
    };
    CHECK(approach(7, -70).norm() == 0);
    CHECK(approach(-17, -36).norm() == 0);
    CHECK(approach(-54, -68).x == Catch::Approx(36).margin(.02));
    CHECK(approach(54, -68).x == Catch::Approx(-36).margin(.02));
    CHECK(approach(200, -68).norm() <= 52.01f);
    CHECK(std::abs(approach(-54, 100).z) <= 16.01f);
    CHECK(flat.contactOffset(pose, {}, 25, 100, anchor, {150, 100}, {1, 0}).norm() == 0);
    for (const float angle : {0.f, .75f, 2.4f, -1.8f})
    {
        const auto eye = anchor + Pointf{420 * std::cos(angle), 420 * std::sin(angle), 210};
        const Camera camera(eye, anchor, 1280, 720, 60, 8);
        const BattleFighterProjection paper{eye, camera.right()};
        const auto hit = anchor + Pointf{0, 0, 68} - camera.right() * 54;
        const auto contact = eye + (hit - eye) * .85f;
        const auto shift = paper.contactOffset(pose, runs, 25, 100, anchor, contact, camera.right());
        const auto expected = camera.project(hit + camera.right() * 36);
        const auto actual = camera.project(contact + shift);
        CHECK(actual.x == Catch::Approx(expected.x).margin(.05));
        CHECK(actual.y == Catch::Approx(expected.y).margin(1));
    }
    BattleAttackEffect shot;
    shot.AttackForm = Battle::BattleAttackForm::Ranged;
    shot.WugongVfx = BattleVfxProfile{};
    shot.Through = 1;
    shot.ImpactFrames = BattleImpactLightFrames;
    shot.Pos = shot.ImpactPosition = {16, 4};
    const auto raw = battleAttackSpriteSamples(shot, shot.Pos).back().position;
    shot.ContactOffset = Pointf{30, 0, -5};
    CHECK((battleAttackSpriteSamples(shot, shot.Pos).back().position - raw).norm() == 0);
    shot.WugongPhase = BattleVfxPhase::Impact;
    const auto burst = battleAttackSpriteSamples(shot, shot.Pos).back().position;
    CHECK((burst - raw - *shot.ContactOffset).norm() == 0);
    std::vector<BattleFogLight> lights;
    appendBattleAttackLights(lights, shot, shot.Pos);
    REQUIRE(lights.size() == 2);
    CHECK((lights.back().position - burst).norm() == 0);
    CHECK(shot.ImpactPosition.x == 16);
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
