#include "BattleFogOfWar.h"
#include "BattleSceneRenderMath.h"
#include "BattleSpriteBatch.h"
#include "Camera.h"
#include "SwarmWorld.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

TEST_CASE("Classic and Swarm share projected tile steps and invert a panning camera", "[battle][scene_render_math][swarm]")
{
    const KysChess::BattleProjection chess{.originCells = 64};
    for (const auto& view : {chess, KysChess::Swarm::Projection})
    {
        const Pointf center{640, 379};
        const auto origin = view.tile(0, 0);
        for (const auto& tile : {Point{-17, 23}, Point{0, 0}, Point{176, -144}, Point{1, 0}})
        {
            const auto world = view.tile(tile.x, tile.y);
            const auto screen = view.screen(world, origin, center);
            CHECK(screen.x == Catch::Approx(center.x + 36 * (tile.x - tile.y)));
            CHECK(screen.y == Catch::Approx(center.y + 18 * (tile.x + tile.y)));
            const auto camera = origin + Pointf{42.25f, -75.5f};
            const auto back = view.world(view.screen(world, camera, center), camera, center);
            CHECK(std::abs(back.x - world.x) < .002f);
            CHECK(std::abs(back.y - world.y) < .002f);
            const auto cell = view.grid(back.x, back.y);
            CHECK(cell.x == tile.x);
            CHECK(cell.y == tile.y);
        }
    }
}

TEST_CASE("Classic depth follows feet across crowd sizes, elevation and shared anchors", "[battle][scene_render_math]")
{
    struct Sprite
    {
        Pointf foot;
        bool fallen{};
        std::size_t insertionOrder{};
    };
    for (int crowd : {0, 144})
    {
        std::vector<Sprite> sprites{
            {{8, 20, 90}}, {{19, 20}, true}, {{-12, 21, 120}}, {{0, 19}},
            {{8, 20}}, {{-6, 20}}, {{17, 20}, true},
        };
        for (int i = 0; i < crowd; ++i)
            sprites.push_back({{float(i % 5), float(22 + (i * 7) % 29)}});
        BattleSceneRenderMath::sortClassicSprites(sprites, &Sprite::foot, &Sprite::fallen);
        constexpr std::array<std::size_t, 7> expected{3, 6, 1, 5, 0, 4, 2};
        for (std::size_t i = 0; i < expected.size(); ++i)
            CHECK(sprites[i].insertionOrder == expected[i]);
        CHECK(std::ranges::is_sorted(sprites, {}, [](const Sprite& s) { return s.foot.y; }));
    }
}

TEST_CASE("Classic sprites keep atlas order and mirrored UVs across wall geometry", "[battle][scene_render_math]")
{
    SDL_Texture page{};
    page.w = 512;
    page.h = 256;
    BattleSpriteBatch batch;
    const Rect frame{64, 16, 128, 128};
    const SDL_FRect box{64, 40, 72, 120};
    const Color tint{255, 180, 60, 204};
    const auto front = batch.sprite(&page, frame, box, tint, true);
    REQUIRE(front.size() == 4);
    CHECK(front[0].tex_coord.x == .375f);
    CHECK(front[0].tex_coord.y == .0625f);
    CHECK(front[2].tex_coord.x == .125f);
    CHECK(front[2].tex_coord.y == .5625f);
    CHECK(front[2].position.x == 136);
    CHECK(front[2].position.y == 160);
    const auto flat = batch.sprite(&page, frame, box, tint, false, {{}, 100, 36, .5f, .5f});
    REQUIRE(flat.size() == 4);
    CHECK(flat.front().color.r == .5f);
    CHECK(flat.front().color.a == Catch::Approx(.8f));
    const auto gradient = batch.sprite(&page, frame, box, tint, false, {{}, 100, 36, .5f, 1.f});
    REQUIRE(gradient.size() == 14);
    CHECK(gradient.front().color.r == .5f);
    CHECK(gradient.back().color.r == 1.f);
    const auto contact = BattleSceneRenderMath::WallFade::classic({100, 126}, .25f, .5f);
    const auto wall = batch.sprite(&page, frame, box, tint, false, {{&contact, 1}, 100, 36, .5f, .5f});
    REQUIRE(wall.size() == 77);
    CHECK(wall[38].color.r == .5f);
    CHECK(wall[38].color.a == Catch::Approx(.2f));
    CHECK(wall[0].color.a == Catch::Approx(.8f));
    const auto last = batch.sprite(&page, frame, box, tint);
    REQUIRE(last.size() == 4);
    CHECK(last.front().tex_coord.x == .125f);
    CHECK(last.front().color.r == 1.f);
    REQUIRE(batch.indices.size() == 6 + 6 + 36 + 360 + 6);
    CHECK(batch.indices[6] == 4);
    CHECK(batch.indices[12] == 8);
    CHECK(batch.indices[48] == 22);
    CHECK(batch.indices[408] == 99);
    CHECK(batch.indices.back() == 102);
    const auto lit = batch.sprite(&page, frame, box, tint, true,
        {.anchorX = 100, .left = .5f, .right = .5f, .lightGrid = BattleWallShading::LightGrid::Full});
    REQUIRE(lit.size() == 49);
    CHECK(lit[24].position.x == 100);
    CHECK(lit[24].position.y == 100);
    CHECK(lit[24].tex_coord.x == .25f);
    CHECK(lit[24].color.r == .5f);
    CHECK(lit[24].color.a == Catch::Approx(.8f));
    BattleWallShading small{.lightGrid = BattleWallShading::LightGrid::Compact};
    const auto decoration = batch.sprite(&page, frame, box, tint, true, small);
    REQUIRE(decoration.size() == 9);
    CHECK(small.gridStride() == 3);
    CHECK(decoration[4].position.x == 100);
    CHECK(decoration[4].position.y == 100);
    CHECK(decoration[4].tex_coord.x == .25f);
    small.contacts = {&contact, 1};
    CHECK(small.gridStride() == 7);
    CHECK(batch.sprite(&page, frame, box, tint, true, small).size() == 77);
}

TEST_CASE("Classic Chess and Swarm share fog at wall joins on both diagonals", "[battle][scene_render_math][swarm][map]")
{
    BattleFogOfWar fog;
    fog.reset(80, 4, std::vector<std::uint8_t>(81 * 81));
    const Pointf center{160, 160};
    for (float rowStep : {36.f, KysChess::Swarm::World::tile(1, 0).y})
        for (int sign : {-1, 1})
        {
            CAPTURE(rowStep, sign);
            const Pointf neighbor = center + Pointf{36, sign * rowStep};
            // A small pool of visibility distinguishes the two projections' row spacing.
            fog.updateVisibility(std::array{neighbor}, 10);
            const auto dark = fog.spriteLight(center, {255, 255, 255, 255}).r / 255.f;
            REQUIRE(dark < 1.f);
            const int right = sign > 0 ? 2 : 1;
            const int left = sign > 0 ? 8 : 4;
            BattleWallShading a, b;
            a.applyFog(fog, center, right, rowStep);
            b.applyFog(fog, neighbor, left, rowStep);
            CHECK(a.left == dark);
            CHECK(b.right == 1.f);
            CHECK(a.right == .5f * (dark + 1.f));
            CHECK(a.right == b.left);
            // Where both branches project to the same side the front wall is visible.
            a.applyFog(fog, center, 15, rowStep);
            CHECK(a.right == (sign > 0 ? b.left : dark));
        }
}

TEST_CASE("Crowd contacts fade only intersecting walls in the current draw", "[battle][scene_render_math]")
{
    using namespace BattleSceneRenderMath;
    FighterWallFades contacts(std::pmr::get_default_resource(), 1);
    const SDL_FRect face{82, 40, 36, 120};
    const Pointf center{100, 220};
    contacts.add(1, center, WallFade::classic({100, 126}, 1, .5f));
    CHECK(contacts.forWall(face, center, 36).empty());
    contacts.addDrawn(WallFade::classic({136, 126}, 1, .5f));
    CHECK(contacts.forWall(face, center, 36).empty());
    contacts.addDrawn(WallFade::classic({104, 126}, 1, .5f));
    const auto fades = contacts.forWall(face, center, 36);
    REQUIRE(fades.size() == 1);
    CHECK(wallOpacityAt(fades, {104, 100}) == wallFadeOpacity(1.f));
    CHECK(wallOpacityAt(fades, {104, 134}) == 1.f);
    contacts.markDrawn(1);
    CHECK(contacts.forWall(face, center, 36).size() == 2);
    contacts.clear();
    CHECK(contacts.forWall(face, center, 36).empty());
}

TEST_CASE("A SWARM foreground fade stays local to its fighter and keeps the chess default", "[battle][scene_render_math][swarm]")
{
    using namespace BattleSceneRenderMath;
    FighterWallFades contacts(std::pmr::get_default_resource(), 2);
    const SDL_FRect face{10, 20, 180, 150};
    const Pointf center{100, 220};
    contacts.add(1, center, WallFade::classic({60,126}, 1, .5f));
    contacts.add(2, center, WallFade::classic({140,126}, 1, .5f));
    CHECK(contacts.forWall(face, center, 36).empty());
    contacts.markDrawn(1, .2f);
    contacts.markDrawn(2);
    for (const auto join : {Pointf{82,220}, Pointf{118,220}})
    {
        const auto fades = contacts.forWall(face, join, 36);
        REQUIRE(fades.size() == 2);
        CHECK(wallOpacityAt(fades, {60,100}) == .2f);
        CHECK(wallOpacityAt(fades, {100,100}) == 1.f);
        CHECK(wallOpacityAt(fades, {140,100}) == wallFadeOpacity(1.f));
    }
}

TEST_CASE("Fighter calibration preserves pivot-relative contacts through cropping", "[battle][scene_render_math][fighter]")
{
    const auto poses = KysChess::readFighterPoses(
        "1.25\n-4 -8 12 0 2 -10 -4 7 -12 -24 -108 48 110\n0 0 0 -96 0 0 0 0 0\n", 2);
    const auto& stance = poses[0];
    const auto original = stance.anchor(50, 140);
    const auto cropped = stance.anchor(38, 132);
    CHECK(original.x == cropped.x + 12 * stance.scale);
    CHECK(original.y == cropped.y + 8 * stance.scale);
    CHECK(stance.feet[0].x == -7.5f);
    CHECK(stance.feet[0].y == 5.f);
    CHECK(stance.feet[1].x == 13.75f);
    CHECK(stance.feet[1].y == -5.f);
    const auto crop = stance.shadowBounds({0, 0, 200, 300}, 38, 132);
    CHECK(crop.x == 14);
    CHECK(crop.y == 24);
    CHECK(crop.w == 48);
    CHECK(crop.h == 110);
    const auto ground = BattleSceneRenderMath::fighterSelection(&stance, 172);
    const auto air = BattleSceneRenderMath::fighterSelection(&poses[1], 48);
    CHECK(ground.x - air.x == 12);
    CHECK(ground.y - air.y == 96);
    CHECK(ground.w == air.w);
    CHECK(ground.h == air.h);
    CHECK(ground.w == 72);
    CHECK(ground.h == 120);
    CHECK(BattleSceneRenderMath::fighterSelection(nullptr, 160).h == 136);
    CHECK(BattleSceneRenderMath::fighterSelection(nullptr, 85).h == 93);
    CHECK_THROWS_AS(KysChess::readFighterPoses("1\n0 0 0 0 3\n", 1), std::invalid_argument);
    CHECK_THROWS_AS(KysChess::readFighterPoses("1\n0 0 0 0 1 1 2\n", 1), std::invalid_argument);
    CHECK_THROWS_AS(KysChess::readFighterPoses("1\n0 0 0 0 0 0 0 0 0\n", 0), std::invalid_argument);
}

TEST_CASE("Sparse fighter banks preserve action IDs and mirror calibrated geometry", "[battle][scene_render_math][fighter]")
{
    using namespace KysChess;
    const auto pairs = pairedFighterFrames({true, true, false, false, true, true, true, true});
    REQUIRE(pairs == std::vector<int>{2, 3, 0, 1, 8, 9, 10, 11, 4, 5, 6, 7});
    CHECK_THROWS_AS(pairedFighterFrames({true}), std::invalid_argument);
    CHECK_THROWS_AS(pairedFighterFrames({true, true, false, true, true}), std::invalid_argument);
    const auto poses = readFighterPoses(
        "1.25\n-4 -8 12 0 2 -10 -4 7 -12 -24 -108 52 110\n0 0 0 -96 0 0 0 0 0\n"
        "1 0 0 0 0 0 0 0 0\n2 0 0 0 0 0 0 0 0\n3 0 0 0 0 0 0 0 0\n4 0 0 0 1 2 3 0 0 0 0\n", pairs.size(), pairs);
    CHECK(poses[2].root.x == 4);
    CHECK(poses[2].feet[0].x == 7.5f);
    CHECK(poses[2].feet[1].x == -13.75f);
    CHECK(poses[2].feet[1].y == -5);
    CHECK(poses[2].shadow.x == -28);
    CHECK(poses[2].selection().x + poses[0].selection().x == -72);
    CHECK(poses[3].pick.y == -96);
    CHECK(poses[8].root.x == -1);
    CHECK(poses[11].feet[0].x == 2.5f);
    CHECK(poses[11].footCount == 1);
}

TEST_CASE("Paper projects both painted soles back to ground at every azimuth", "[battle][scene_render_math][fighter]")
{
    const Pointf actor{118, 254, 0};
    for (const float angle : {-2.2f, -.5f, 0.f, 1.57f, 2.5f})
    {
        for (const float height : {80.f, 190.f, 520.f})
        {
            const Pointf eye{actor.x + 380 * std::cos(angle), actor.y + 380 * std::sin(angle), height};
            const Camera camera(eye, actor, 1280, 720, 60, 8);
            for (const FPoint foot : {FPoint{-31, 9}, FPoint{17, -12}})
            {
                const auto ground = BattleSceneRenderMath::paperSoleOnGround(eye, actor, camera.right(), foot);
                const auto sole = actor + camera.right() * foot.x - Pointf{0, 0, foot.y};
                CHECK(ground.z == 0);
                CHECK(camera.project(ground).x == Catch::Approx(camera.project(sole).x).margin(.002));
                CHECK(camera.project(ground).y == Catch::Approx(camera.project(sole).y).margin(.002));
                const auto lifted = BattleSceneRenderMath::paperSoleOnGround(
                    eye, actor + Pointf{0, 0, 50}, camera.right(), foot);
                CHECK(ground.x == lifted.x);
                CHECK(ground.y == lifted.y);
            }
        }
    }
}

TEST_CASE("Strike culling uses the revealed mesh even when its pivot is offscreen", "[battle][scene_render_math]")
{
    using namespace BattleSceneRenderMath;
    const auto visible = [](FPoint hand, float angle, float reveal) {
        return spriteIntersectsCanvas(revealedDirectionalSprite(
            hand, {100, 20}, {50, 10}, {1, 1}, angle, reveal, {}, 2), 320, 180);
    };
    CHECK_FALSE(visible({-51, 40}, 0, 1));
    CHECK(visible({-49, 40}, 0, 1));
    CHECK(visible({350, 40}, 0, 1));
    CHECK_FALSE(visible({350, 40}, 0, .5f));
    CHECK(visible({40, -40}, 1.57f, 1));
    CHECK_FALSE(visible({40, 231}, 1.57f, 1));
}

TEST_CASE("cropped VFX intersect the original reveal ramp without shifting it", "[battle][scene_render_math]")
{
    using BattleSceneRenderMath::revealedDirectionalSprite;
    const auto crop = [](float left, float width, float reveal) {
        return revealedDirectionalSprite({100, 80}, {width, 10}, {60 - left, 5},
            {1, 1}, 0, reveal, {11, 7}, 2, left);
    };
    const auto full = crop(0, 100, .5f);
    const auto clipped = crop(36, 40, .5f);
    CHECK(clipped.positions[0].x == 76);
    CHECK(clipped.opacity[0] == Catch::Approx(.5f));
    CHECK(clipped.source[0].x == 11);
    CHECK(clipped.positions[2].x == full.positions[2].x);
    CHECK(clipped.opacity[2] == 1);
    const auto hidden = crop(0, 20, .5f);
    CHECK(hidden.positions[0].x == hidden.positions[4].x);
    CHECK(hidden.source[0].x == 51);
    const auto visible = crop(70, 20, 1);
    CHECK(visible.positions[0].x == 110);
    CHECK(visible.source[0].x == 11);
}

TEST_CASE("Additive lighting retains every triangle connected to a lit vertex", "[battle][scene_render_math][lighting]")
{
    std::array colors{Color{0, 0, 0, 255}, Color{0, 0, 0, 255}, Color{0, 0, 0, 255}, Color{24, 18, 6, 255}};
    constexpr std::array indices{0, 1, 2, 2, 1, 3, 0, 2, 3};
    std::vector<int> visible;
    BattleSceneRenderMath::collectLitTriangles(colors, indices, visible);
    CHECK((visible == std::vector{2, 1, 3, 0, 2, 3}));
    colors.back().r = colors.back().g = colors.back().b = 0;
    BattleSceneRenderMath::collectLitTriangles(colors, indices, visible);
    CHECK(visible.empty());
}

TEST_CASE("Actor lighting covers extended poses beyond the old body rectangle", "[battle][scene_render_math][lighting]")
{
    BattleSceneRenderMath::SpriteSurfaceMesh mesh;
    mesh.build({300, 256}, {110, 210}, 8);
    REQUIRE(mesh.local.size() == mesh.source.size());
    REQUIRE_FALSE(mesh.local.empty());
    CHECK(mesh.local.front().x == Catch::Approx(-110));
    CHECK(mesh.local.front().z == Catch::Approx(210));
    CHECK(mesh.local.back().x == Catch::Approx(190));
    CHECK(mesh.local.back().z == Catch::Approx(-46));
    CHECK(mesh.source.front().x == 0);
    CHECK(mesh.source.front().y == 0);
    CHECK(mesh.source.back().x == 300);
    CHECK(mesh.source.back().y == 256);
}

TEST_CASE("Actor lighting clips transparent padding at the original mesh boundaries", "[battle][scene_render_math][lighting]")
{
    BattleSceneRenderMath::SpriteSurfaceMesh full, clipped;
    full.build({45, 31}, {24, 26}, 8);
    clipped.build({45, 31}, {24, 26}, 8, Rect{16, 9, 13, 12});
    REQUIRE(clipped.source.size() == 9);
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 3; ++x)
        {
            CHECK(clipped.source[y * 3 + x].x == full.source[(y + 1) * 7 + x + 2].x);
            CHECK(clipped.source[y * 3 + x].y == full.source[(y + 1) * 7 + x + 2].y);
        }
    CHECK(clipped.indices.size() == 24);
    clipped.build({45, 31}, {24, 26}, 8, Rect{});
    CHECK(clipped.indices.empty());
}

TEST_CASE("Projectile orientation follows the projected screen direction", "[battle][scene_render_math]")
{
    using BattleSceneRenderMath::projectedProjectileAngle;
    CHECK(projectedProjectileAngle({20, 30}, {30, 30}) == Catch::Approx(0));
    CHECK(projectedProjectileAngle({20, 30}, {20, 40}) == Catch::Approx(1.57079632679));
    CHECK(projectedProjectileAngle({20, 30}, {30, 35}) == Catch::Approx(0.463647609));
    CHECK(std::abs(projectedProjectileAngle({20, 30}, {10, 30})) == Catch::Approx(3.14159265359));
}

TEST_CASE("Launching sprites reveal full sized artwork without moving the tip or squeezing the core", "[battle][scene_render_math]")
{
    for (const float angle : {0.0f, .7f, 3.14159265f})
        for (const float reveal : {.05f, .25f, .75f, 1.0f})
        for (const float thickness : {.25f, 1.0f, 1.5f})
        {
            CAPTURE(angle, reveal, thickness);
            const auto mesh = BattleSceneRenderMath::revealedDirectionalSprite(
                {400, 300}, {208, 104}, {183, 52}, {1.5f, thickness}, angle, reveal, {}, 1);
            const auto complete = BattleSceneRenderMath::revealedDirectionalSprite(
                {400, 300}, {208, 104}, {183, 52}, {1.5f, thickness}, angle, 1, {}, 1);
            const auto hd = BattleSceneRenderMath::revealedDirectionalSprite(
                {400, 300}, {208, 104}, {183, 52}, {1.5f, thickness}, angle, reveal, {37, 83}, 2);
            for (std::size_t i = 0; i < mesh.source.size(); ++i)
            {
                CHECK(hd.source[i].x == Catch::Approx(37 + mesh.source[i].x * 2));
                CHECK(hd.source[i].y == Catch::Approx(83 + mesh.source[i].y * 2));
                CHECK(hd.positions[i].x == mesh.positions[i].x);
                CHECK(hd.positions[i].y == mesh.positions[i].y);
            }
            CHECK(mesh.positions[4].x == Catch::Approx(complete.positions[4].x));
            CHECK(mesh.positions[4].y == Catch::Approx(complete.positions[4].y));
            // 裁線位於手部平面；貼圖距離與畫面距離保持固定比例，含任意旋轉。
            CHECK(mesh.source[0].x == Catch::Approx(183 * (1 - reveal)));
            for (const int i : {0, 2, 4})
                CHECK(std::hypot(mesh.positions[i + 1].x - mesh.positions[i].x,
                    mesh.positions[i + 1].y - mesh.positions[i].y) == Catch::Approx(104 * thickness));
            CHECK(std::hypot(mesh.positions[4].x - mesh.positions[2].x,
                mesh.positions[4].y - mesh.positions[2].y)
                == Catch::Approx((mesh.source[4].x - mesh.source[2].x) * 1.5f));
            CHECK(mesh.opacity[0] == (reveal < 1 ? 0 : 1));
            CHECK(mesh.opacity[2] == 1);
        }
}

TEST_CASE("Crowded battle numbers stay at their character anchor", "[battle][scene_render_math]")
{
    for (int i = 0; i < 12; ++i)
    {
        const auto placed = BattleSceneRenderMath::placeFloatingText({610, 380, 60, 22}, {1280, 720});
        CHECK(placed.x == 610);
        CHECK(placed.y == 380);
    }
}

TEST_CASE("Battle labels remain on screen at the edges", "[battle][scene_render_math]")
{
    for (const UiRect desired : {UiRect{-80, -20, 100, 24}, UiRect{1260, 710, 100, 24}})
    {
        const auto placed = BattleSceneRenderMath::placeFloatingText(desired, {1280, 720});
        CHECK(placed.x >= 16);
        CHECK(placed.y >= 16);
        CHECK(placed.x + placed.w <= 1264);
        CHECK(placed.y + placed.h <= 704);
    }
}

TEST_CASE("BattleSceneRenderMath_ConvertsFaceTowardsToRenderVector", "[battle][scene_render_math]")
{
    CHECK(BattleSceneRenderMath::realTowardsFromFaceTowards(Towards_RightDown).x == 1);
    CHECK(BattleSceneRenderMath::realTowardsFromFaceTowards(Towards_RightDown).y == 1);
    CHECK(BattleSceneRenderMath::realTowardsFromFaceTowards(Towards_RightUp).x == 1);
    CHECK(BattleSceneRenderMath::realTowardsFromFaceTowards(Towards_RightUp).y == -1);
    CHECK(BattleSceneRenderMath::realTowardsFromFaceTowards(Towards_LeftDown).x == -1);
    CHECK(BattleSceneRenderMath::realTowardsFromFaceTowards(Towards_LeftDown).y == 1);
    CHECK(BattleSceneRenderMath::realTowardsFromFaceTowards(Towards_LeftUp).x == -1);
    CHECK(BattleSceneRenderMath::realTowardsFromFaceTowards(Towards_LeftUp).y == -1);
}

TEST_CASE("BattleSceneRenderMath_ResolvesFallbackFightStyle", "[battle][scene_render_math]")
{
    const BattleFightLayout layout{{ 0, 0, 0, 6, 0 }};
    CHECK(layout.resolve(0) == 3);
    CHECK(layout.resolve(2) == 3);
    CHECK(layout.resolve(-1) == 3);
}

TEST_CASE("Standing style selects a strip without changing attacks or their fallback", "[battle][scene_render_math][idle]")
{
    BattleFightLayout layout{{ 0, 7, 0, 6, 4 }};
    layout.readIdleStyle(" 3\r\n");
    CHECK(layout.resolve(-1) == 3);
    CHECK(layout.resolve(1) == 1);
    CHECK(layout.resolve(0) == 1);
    for (int facing = 0; facing < 4; ++facing)
    {
        const auto direction = BattleSceneRenderMath::realTowardsFromFaceTowards(facing);
        CHECK(BattleSceneRenderMath::calRenderUnitPic(layout, direction, -1, 9) == 28 + 6 * facing);
        CHECK(BattleSceneRenderMath::calRenderUnitPic(layout, direction, 3, 3) == 28 + 6 * facing + 3);
        CHECK(BattleSceneRenderMath::calRenderUnitPic(layout, direction, 0, 2) == 7 * facing + 2);
    }
    for (const auto text : {"2", "5", "-1", "1,3", "1\n3", "bad"})
        CHECK_THROWS_AS(layout.readIdleStyle(text), std::invalid_argument);
    layout.readIdleStyle("");
    CHECK(layout.resolve(-1) == 1);
}

TEST_CASE("BattleSceneRenderMath_CalculatesRenderPicFromFramesAndFacing", "[battle][scene_render_math]")
{
    const BattleFightLayout frames{{ 4, 5, 6, 7, 8 }};
    Pointf rightDown{ 1, 1, 0 };
    Pointf leftUp{ -1, -1, 0 };

    CHECK(BattleSceneRenderMath::calRenderUnitPic(frames, rightDown, -1, 0) == 4 * Towards_RightDown);
    CHECK(BattleSceneRenderMath::calRenderUnitPic(frames, leftUp, 2, 3) == 4 * 4 + 5 * 4 + 6 * Towards_LeftUp + 3);
}

TEST_CASE("BattleSceneRenderMath_ClampsPastActionEndToDeclaredLastFrame", "[battle][scene_render_math]")
{
    const BattleFightLayout frames{{ 4, 5, 6, 7, 8 }};
    Pointf leftUp{ -1, -1, 0 };
    const int style = 2;
    const int lastFrame = frames.counts[style] - 1;
    const int lastPic = 4 * 4 + 5 * 4 + frames.counts[style] * Towards_LeftUp + lastFrame;

    CHECK(BattleSceneRenderMath::calRenderUnitPic(frames, leftUp, style, lastFrame) == lastPic);
    CHECK(BattleSceneRenderMath::calRenderUnitPic(frames, leftUp, style, lastFrame + 20) == lastPic);
}

TEST_CASE("BattleSceneRenderMath_DecreasesValuesToZero", "[battle][scene_render_math]")
{
    int integerValue = 2;
    BattleSceneRenderMath::decreaseToZero(integerValue);
    CHECK(integerValue == 1);
    BattleSceneRenderMath::decreaseToZero(integerValue);
    CHECK(integerValue == 0);
    BattleSceneRenderMath::decreaseToZero(integerValue);
    CHECK(integerValue == 0);

    float floatValue = 0.25f;
    BattleSceneRenderMath::decreaseToZero(floatValue, 0.5f);
    CHECK(floatValue == 0.0f);
}

TEST_CASE("BattleSceneRenderMath_AppliesHurtFlashColorOnlyDuringActiveTimer", "[battle][scene_render_math]")
{
    Color base{ 10, 20, 30, 40 };

    CHECK(BattleSceneRenderMath::hurtFlashColor(0, base).r == 10);
    const auto hit = BattleSceneRenderMath::hurtFlashColor(3, base);
    CHECK(hit.r > base.r);
    CHECK(hit.r < 70);
    CHECK(hit.g > base.g);
    CHECK(hit.b > base.b);
    CHECK(BattleSceneRenderMath::hurtFlashColor(2, base).r < hit.r);
    CHECK(BattleSceneRenderMath::hurtFlashColor(3, base).a == 40);
}

TEST_CASE("BattleSceneRenderMath_ClampsPaperCameraWithoutClassicHalfY", "[battle][scene_render_math]")
{
    const Pointf inside{ 2000.0f, 4000.0f, 35.0f };
    const auto unchanged = BattleSceneRenderMath::clampPaperCameraCenter(inside, 4608.0f, 4608.0f);

    CHECK(unchanged.x == 2000.0f);
    CHECK(unchanged.y == 4000.0f);
    CHECK(unchanged.z == 0.0f);

    const Pointf outside{ -20.0f, 4700.0f, 9.0f };
    const auto clamped = BattleSceneRenderMath::clampPaperCameraCenter(outside, 4608.0f, 4608.0f);

    CHECK(clamped.x == 0.0f);
    CHECK(clamped.y == 4608.0f);
    CHECK(clamped.z == 0.0f);
}

TEST_CASE("Role info uses the visible standing height in both cameras", "[battle][scene_render_math]")
{
    CHECK(BattleSceneRenderMath::paperRoleInfoAnchorZ(120, std::nullopt) == 120.0f);
    CHECK(BattleSceneRenderMath::paperRoleInfoAnchorZ(-12, std::nullopt) == 0.0f);
    CHECK(BattleSceneRenderMath::paperRoleInfoAnchorZ(300, Rect{0, 15, 50, 68}) == 68.0f);
    CHECK(BattleSceneRenderMath::classicRoleInfoAnchorZ(120, std::nullopt) == 120.0f);
    CHECK(BattleSceneRenderMath::classicRoleInfoAnchorZ(120, Rect{0, 15, 50, 95}) == 105.0f);
    CHECK(BattleSceneRenderMath::paperRoleInfoAnchorZ(120, Rect{0, 15, 50, 95}) == 95.0f);
}

TEST_CASE("Status bars distinguish critical, empty, damaged and full health", "[battle][scene_render_math]")
{
    using BattleSceneRenderMath::statusBarFillWidth;
    CHECK(statusBarFillWidth(0, 1000) == 0);
    CHECK(statusBarFillWidth(1, 1000) == 1);
    CHECK(statusBarFillWidth(500, 1000) == 24);
    CHECK(statusBarFillWidth(999, 1000) == 47);
    CHECK(statusBarFillWidth(1000, 1000) == 48);
    CHECK(statusBarFillWidth(2000, 1000) == 48);
}

TEST_CASE("Compact health bars stay centered across the former collision threshold", "[battle][scene_render_math]")
{
    using namespace BattleSceneRenderMath;
    CHECK(ManaOffset == 7);
    CHECK(ManaBarHeight == 3);
    CHECK(ActionOffset == 11);
    CHECK(CooldownBarHeight == 2);
    CHECK(RecoveryBarHeight == 4);
    for (int gap : {0, 39, 40, 52})
    {
        const auto first = roleHealthBar({100, 200}, 0);
        const auto second = roleHealthBar({float(100 + gap), 200}, 0);
        CHECK((first == UiRect{76, 182, 48, 6}));
        CHECK(second.x - first.x == gap);
        CHECK(second.y == first.y);
    }
}

TEST_CASE("Health bars and their hit regions respect the visible camera crop", "[battle][scene_render_math]")
{
    using namespace BattleSceneRenderMath;
    const auto bar = roleHealthBar({640, 190}, 180);
    CHECK((bar == UiRect{616, 183, 48, 6}));
    const auto hit = barHitBounds(bar, {320, 180, 640, 360}, {1280, 720});
    CHECK((hit == UiFloatRect{590, 4, 100, 16}));
    CHECK(roleHealthBar({640, 100}, 180).y < 180);
}

TEST_CASE("HP paints above resources and the inspected fighter paints last in each row", "[battle][scene_render_math]")
{
    using namespace BattleSceneRenderMath;
    std::array anchors{RoleBarAnchor{2, {100, 200}}, RoleBarAnchor{4, {100, 200}},
        RoleBarAnchor{7, {100, 190}}};
    std::vector<int> order;
    forEachRoleBar(anchors, 2, [&](const RoleBarAnchor& anchor, BarLayer layer, bool inspected)
    {
        CHECK(inspected == (anchor.unitId == 2));
        order.push_back(anchor.unitId);
        if (order.size() <= 3) CHECK(layer == BarLayer::Action);
        else if (order.size() <= 6) CHECK(layer == BarLayer::Mana);
        else if (order.size() <= 9) CHECK(layer == BarLayer::Pause);
        else CHECK(layer == BarLayer::Health);
    });
    CHECK((order == std::vector{7, 4, 2, 7, 4, 2, 7, 4, 2, 7, 4, 2}));
    order.clear();
    forEachRoleBar(anchors, -1, [&](const RoleBarAnchor& anchor, BarLayer layer, bool inspected)
    {
        CHECK_FALSE(inspected);
        if (layer == BarLayer::Health) order.push_back(anchor.unitId);
    });
    CHECK((order == std::vector{7, 2, 4}));
}

TEST_CASE("Role bar overlap helpers detect front occlusion and preserve low-HP priority", "[battle][scene_render_math]")
{
    using namespace BattleSceneRenderMath;
    const UiRect backHp = roleHealthBar({100, 190}, 0);
    const UiRect frontHp = roleHealthBar({120, 196}, 0);
    const UiRect distantHp = roleHealthBar({220, 200}, 0);
    const std::array bounds{
        roleBarStackBounds(backHp),
        roleBarStackBounds(frontHp),
        roleBarStackBounds(distantHp),
    };
    CHECK(isRoleBarOccludedByFront(bounds, 0));
    CHECK_FALSE(isRoleBarOccludedByFront(bounds, 1));
    CHECK_FALSE(isRoleBarOccludedByFront(bounds, 2));

    // A front bar 15 px below HP overlaps a controlled unit's extended pause backing (bottom exclusive = hp.y + 16),
    // but clears a normal bar stack (bottom exclusive = hp.y + 14).
    const UiRect pauseEdgeFront = roleHealthBar({100, 205}, 0);
    CHECK(pauseEdgeFront.y - backHp.y == 15);
    CHECK_FALSE(roleBarsOverlap(roleBarStackBounds(backHp, false, false), roleBarStackBounds(pauseEdgeFront)));
    CHECK(roleBarsOverlap(roleBarStackBounds(backHp, false, true), roleBarStackBounds(pauseEdgeFront)));

    const UiRect feignedBounds = roleBarStackBounds(frontHp, true);
    CHECK(feignedBounds.y == frontHp.y + ActionOffset - 1);
    CHECK(feignedBounds.h == RecoveryBarHeight + 2);

    CHECK(isLowHealthForBarPriority(24, 100));
    CHECK_FALSE(isLowHealthForBarPriority(25, 100));
    CHECK_FALSE(isLowHealthForBarPriority(0, 0));
}

TEST_CASE("BattleSceneRenderMath_UsesStablePaperFloatingTextHeight", "[battle][scene_render_math]")
{
    CHECK(BattleSceneRenderMath::paperFloatingTextAnchorZ() == 80.0f);
}

TEST_CASE("BattleSceneRenderMath_MapsClassicZoomSubRectIntoSceneTexture", "[battle][scene_render_math]")
{
    const Rect base{500, 300, 1280, 720};
    const Rect zoomed{820, 460, 640, 360};
    const Rect dest{0, 0, 1280, 720};
    const auto src = BattleSceneRenderMath::classicZoomSourceRect(base, zoomed, dest, 1280, 720);
    CHECK(src.x == 320);
    CHECK(src.y == 160);
    CHECK(src.w == 640);
    CHECK(src.h == 360);

    const auto clamped = BattleSceneRenderMath::classicZoomSourceRect(base, {400, 200, 1500, 900}, dest, 1280, 720);
    CHECK(clamped.x == 0);
    CHECK(clamped.y == 0);
    CHECK(clamped.w == 1280);
    CHECK(clamped.h == 720);
}

TEST_CASE("BattleSceneRenderMath_ClassicOverlayMatchesSpriteAtMapEdgesAndDuringZoom", "[battle][scene_render_math]")
{
    // When camera shake clips the left map edge (baseWorld.x=0, baseWorld.w=1250, sceneDest.x=30) without zoom, overlays must stay 1:1 aligned with sprites.
    const Rect baseWorld{0, 0, 1250, 700};
    const Rect sceneDest{30, 20, 1280, 720};
    const auto noZoom = BattleSceneRenderMath::makeClassicOverlayTransform(baseWorld, sceneDest, {0, 0, 1280, 720}, 1280, 720);
    const auto uiAtOrigin = noZoom.worldToUi(0.0, 0.0);
    CHECK(uiAtOrigin.x == Catch::Approx(30.0f));
    CHECK(uiAtOrigin.y == Catch::Approx(20.0f));
    const auto uiAtUnit = noZoom.worldToUi(400.0, 200.0);
    CHECK(uiAtUnit.x == Catch::Approx(430.0f));
    CHECK(uiAtUnit.y == Catch::Approx(220.0f));
    CHECK(noZoom.scale.x == Catch::Approx(1.0f));

    // During death-camera zoom, the cropped sceneSource stretches to fill the UI canvas, so a sprite at sceneSource's top-left must map to UI (0, 0).
    const Rect zoomedWorld{200, 100, 640, 360};
    const Rect zoomSrc = BattleSceneRenderMath::classicZoomSourceRect(baseWorld, zoomedWorld, sceneDest, 1280, 720);
    CHECK(zoomSrc.x == 230);
    CHECK(zoomSrc.y == 120);
    const auto zoomed = BattleSceneRenderMath::makeClassicOverlayTransform(baseWorld, sceneDest, zoomSrc, 1280, 720);
    const auto zoomedTopLeft = zoomed.worldToUi(200.0, 100.0);
    CHECK(zoomedTopLeft.x == Catch::Approx(0.0f));
    CHECK(zoomedTopLeft.y == Catch::Approx(0.0f));
    const auto zoomedCenter = zoomed.worldToUi(520.0, 280.0);
    CHECK(zoomedCenter.x == Catch::Approx(640.0f));
    CHECK(zoomedCenter.y == Catch::Approx(360.0f));
    CHECK(zoomed.scale.x == Catch::Approx(2.0f));
}
TEST_CASE("Scaled directional sprites keep the tip anchored in every direction", "[battle][scene_render_math]")
{
    const FPoint desired{640, 360};
    const FPoint size{192, 96};
    const FPoint anchor{168, 48};
    for (const float scaleX : {0.04f, 0.25f, 0.75f, 1.0f})
        for (int i = 0; i < 8; ++i)
        {
            const float angle = i * float(M_PI) / 4;
            const FPoint scale{scaleX, 1};
            const auto command = BattleSceneRenderMath::directionalSpriteRenderPosition(
                desired, size, anchor, scale, angle);
            const FPoint center{float(int(size.x * scale.x)) / 2, size.y / 2};
            const FPoint local{anchor.x * scale.x - center.x, anchor.y - center.y};
            const FPoint actual{command.x - anchor.x + center.x + local.x * std::cos(angle) - local.y * std::sin(angle),
                command.y - anchor.y + center.y + local.x * std::sin(angle) + local.y * std::cos(angle)};
            CHECK(actual.x == Catch::Approx(desired.x));
            CHECK(actual.y == Catch::Approx(desired.y));
        }
}

TEST_CASE("A fighter behind multiple sprites keeps a clear core and a soft depth transition", "[battle][swarm][vfx]")
{
    const BattleSceneRenderMath::WallFade focus{{100, 100}, 0.f, 40, 60, .5f};
    CHECK(focus.sample({100, 100}) == 0);
    CHECK(focus.sample({120, 100}) == 0);
    CHECK(focus.sample({100, 70}) == 0);
    CHECK(focus.sample({130, 100}) > 0);
    CHECK(focus.sample({130, 100}) < 1);
    CHECK(focus.sample({140, 100}) == 1);
    CHECK(focus.sample({100, 163}) == 1);
}
