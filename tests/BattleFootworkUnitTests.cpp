#include "BattleFootwork.h"
#include "BattleRuntimeStateTestHelpers.h"
#include "BattleSceneRenderCommon.h"
#include "BattleSceneTestRuntimeFixture.h"
#include "BattleVfxRenderer.h"
#include "Camera.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

namespace
{
using namespace KysChess;
using namespace KysChess::Battle;

FighterPose stance(float width = 42)
{
    FighterPose pose{1};
    pose.footCount = 2;
    pose.feet = {{{width * .5f, 0}, {-width * .5f, -12}}};
    return pose;
}

BattleFootwork stride(float phase, bool fast = false)
{
    return {.distance = phase * 108, .period = 108, .weight = 1, .fast = fast};
}

TEST_CASE("Footwork needs a sustained approach and room before contact", "[battle][footwork]")
{
    BattleRuntimeState runtime;
    runtime.movement.config.tileWidth = 48;
    BattleRuntimeUnitRecord enemy;
    enemy.id = 4;
    enemy.team = 1;
    enemy.motion.position = {640, 0};
    runtime.units.append(std::move(enemy));
    auto& target = runtime.units.require(4);
    BattleRuntimeUnitRecord unit;
    unit.movement.targetId = 4;
    unit.reach = 100;
    BattleFootwork motion;
    const auto advance = [&](float dx) {
        unit.motion.position.x += dx;
        unit.stride.advance({dx, 0}, runtime.movement.config.tileWidth);
        motion.advance(unit, runtime);
    };
    const auto pause = [&] {
        unit.stride.pause();
        motion.advance(unit, runtime);
    };

    SECTION("Opposing corrections, a stop and an in-range backstep stay in guard")
    {
        for (int i = 0; i < 10; ++i)
        {
            advance(8);
            advance(-8);
        }
        advance(16);
        pause();
        advance(16);
        CHECK(motion.distance < 0);
        advance(8);
        CHECK(motion.weight == 0);
        advance(12);
        CHECK(motion.weight > 0);
        for (int i = 0; i < 10; ++i)
        {
            unit.motion.position.x -= 6;
            pause();
            CHECK(motion.weight == 0);
        }
    }
    SECTION("Do not begin a last-moment step toward an incoming attack")
    {
        target.motion.position.x = 184;
        for (int i = 0; i < 5; ++i)
        {
            target.motion.position.x -= 8;
            advance(8);
            CHECK(motion.distance < 0);
        }
    }
    SECTION("A retreating enemy just beyond reach can still lead a long pursuit")
    {
        target.motion.position.x = 108;
        for (int i = 0; i < 7; ++i)
        {
            target.motion.position.x += 8;
            advance(8);
            CHECK((motion.weight > 0) == (i == 6));
        }
        advance(8);
        CHECK(motion.weight == 0);
    }
    SECTION("Two footfalls cover three tiles independent of playback speed")
    {
        advance(12);
        advance(12);
        for (int i = 0; i < 6; ++i) advance(12);
        CHECK(motion.distance / motion.period == Catch::Approx(.5));
        unit.motion.movementDashFrames = 5;
        pause();
        CHECK(motion.distance / motion.period == Catch::Approx(.5));
        pause();
        CHECK(motion.weight == 0);
    }
    SECTION("Only travel above a third of a tile per tick triggers a burst")
    {
        advance(16);
        advance(16);
        advance(16);
        REQUIRE(motion.weight > 0);
        CHECK_FALSE(motion.fast);
        advance(17);
        advance(17);
        REQUIRE(motion.fast);
        CHECK(motion.weight > 0);
        advance(16);
        CHECK_FALSE(motion.fast);
    }
    SECTION("A rapid movement dash returns to stepping when it slows")
    {
        for (int i = 4; i >= 0; --i)
        {
            unit.motion.movementDashFrames = i;
            advance(32);
            REQUIRE(motion.fast);
            CHECK(motion.distance / motion.period == Catch::Approx((4 - i) * .25));
        }
        advance(6);
        CHECK_FALSE(motion.fast);
        CHECK(motion.weight == 0);
        advance(6);
        CHECK(motion.weight > 0);
    }
    SECTION("Combat, displacement and lost targets break the stride immediately")
    {
        advance(12);
        advance(12);
        advance(12);
        REQUIRE(motion.weight > 0);
        SECTION("windup") { unit.pendingCast.emplace(); }
        SECTION("attack") { unit.animation.actType = 0; }
        SECTION("attack dash") { unit.animation.operation = BattleOperationType::Dash; }
        SECTION("forced movement") { unit.motion.knockbackFrames = 1; }
        SECTION("recovery") { unit.motion.postDashRetreatFrames = 1; }
        SECTION("airborne") { unit.motion.position.z = 8; }
        SECTION("control") { Test::seedStatusClock(unit.status, BattleStatusKind::Stun, 4); }
        SECTION("feigned death") { unit.alive = false; unit.feignedDeathFrames = 5; }
        SECTION("death") { unit.alive = false; }
        SECTION("lost target") { unit.movement.targetId = -1; }
        SECTION("defeated target") { target.alive = false; }
        advance(12);
        CHECK(motion.distance < 0);
        CHECK(motion.weight == 0);
    }
}

TEST_CASE("Alternating steps preserve the original upper body and mirrored foot order", "[battle][footwork]")
{
    const auto pose = stance();
    const auto mirrored = mirrorFighterPose(pose);
    for (int i = 0; i <= 32; ++i)
    {
        const auto motion = stride(i / 32.f);
        const auto a = BattleFootworkPose::sample(motion, {1, 0}, true, pose, {}, 0, 0);
        const auto b = BattleFootworkPose::sample(motion, {-1, 0}, false, mirrored, {}, 0, 0);
        REQUIRE(a.articulation == 1);
        CHECK(std::min(a.lift(0), a.lift(1)) == 0);
        if (i == 8 || i == 24)
            CHECK(a.lift(0) + a.lift(1) < .001f);
        const Pointf face{2, -105}, neck{1, -89}, blade{61, -68};
        for (const auto point : {face, blade})
            CHECK((a.transform(point) - a.transform(neck)).norm() == Catch::Approx((point - neck).norm()).margin(.001));
        for (int foot = 0; foot < 2; ++foot)
        {
            const auto p = a.transform(a.legs[foot].sole);
            CHECK(a.ground(foot).x == Catch::Approx(p.x));
            CHECK(a.ground(foot).y == Catch::Approx(p.y + a.legs[foot].lift).margin(.001));
            CHECK(a.ground(foot).x == Catch::Approx(-b.ground(foot).x).margin(.001));
            CHECK(a.ground(foot).y == Catch::Approx(b.ground(foot).y).margin(.001));
        }
        if (i == 0 || i == 16)
        {
            const int support = i == 0 ? 1 : 0;
            CHECK(a.legs[support].lift == 0);
            CHECK(a.legs[1 - support].lift > 5);
        }
    }
}

TEST_CASE("A guard step carries the head steadily without splaying the boots", "[battle][footwork]")
{
    for (float width : {18.f, 42.f, 72.f})
    {
        const auto pose = stance(width);
        const auto sample = [&](int i) {
            return BattleFootworkPose::sample(stride(i / 64.f), {1, 0}, true, pose, {}, 0, 0);
        };
        const Pointf head{0, -105};
        float previous = sample(0).upper(head).x;
        const float travel = stride(0).period / 64;
        for (int i = 1; i <= 64; ++i)
        {
            const auto step = sample(i);
            const float current = step.upper(head).x;
            // The head should keep pace with the fighter through each footfall.
            CHECK(std::abs(current - previous) < .2f * travel);
            CHECK(step.ground(0).x - step.ground(1).x <= 1.16f * width);
            previous = current;
        }
    }
}

TEST_CASE("A continuous robe limits stride and only a fast glide leaves echoes", "[battle][footwork]")
{
    std::vector<FighterRun> cloth;
    for (int16_t y = 104; y < 118; ++y) cloth.push_back({y, 26, 54});
    const auto pose = stance(32);
    const auto free = BattleFootworkPose::sample(stride(.25f), {1, 0}, true, pose, {}, 40, 120);
    const auto robe = BattleFootworkPose::sample(stride(.25f), {1, 0}, true, pose, cloth, 40, 120);
    CHECK(robe.ground(0).x < free.ground(0).x);
    auto one = stance();
    one.footCount = 1;
    for (auto guard : {one, stance(9)})
    {
        const auto glide = BattleFootworkPose::sample(stride(.5f), {1, 0}, true, guard, {}, 0, 0);
        CHECK(glide.articulation == 0);
        CHECK(glide.echo == 0);
        CHECK(glide.rise > 4);
    }
    const auto burst = BattleFootworkPose::sample(stride(.5f, true), {1, 0}, true, pose, {}, 0, 0);
    CHECK(burst.articulation == 0);
    CHECK(burst.echo > 0);
    CHECK(burst.echo < .3f);
}

TEST_CASE("A paused scene holds the stride and a new battle starts from its own formation", "[battle][footwork]")
{
    BattleSceneTest::StoreFixture scene({BattleSceneTest::makeSetupUnit(2, 0, 4, 7, {240, 300})});
    CHECK(scene.store.requirePresentation(2).footwork.previous.x == 240);
    scene.store.requirePresentation(2).footwork = stride(.35f);
    scene.store.synchronizeRuntimeUnits();
    scene.store.resetPaperFacing();
    CHECK(scene.store.requirePresentation(2).footwork.distance == Catch::Approx(.35f * 108));
    scene.store.initialize(scene.session);
    CHECK(scene.store.requirePresentation(2).footwork.distance < 0);
    CHECK(scene.store.requirePresentation(2).footwork.previous.y == 300);
    CHECK(scene.session.runtime().movement.frame == 0);
}

TEST_CASE("Fallen fighters keep their impact pose and lie flat along their landing path", "[battle][footwork]")
{
    for (float side : {-1.f, 1.f})
    {
        const BattleFallenPose away({}, {side, -1}, {});
        CHECK(away.impact.classicAngle == 0);
        CHECK(away.impact.headOnRight == (side > 0));
        BattleFallenPose pose({10, 20, 5}, {side, 1, 3}, {});
        pose.observeLanding({10 + side, 21, 2});
        CHECK(pose.launch.has_value());
        const Pointf center{10 + side * 30, 60, 0};
        pose.observeLanding(center);
        pose.observeLanding({100, 100, 0});
        CHECK_FALSE(pose.launch);
        CHECK(pose.impact.classicAngle == (side > 0 ? 42 : -42));
        CHECK(pose.direction.x == Catch::Approx(side * .6f));
        CHECK(pose.direction.y == Catch::Approx(.8f));
        const auto corners = BattleSceneRenderCommon::fallenGroundCorners(pose, center, 100, 60);
        for (auto p : corners) CHECK(p.z == 0);
        CHECK(((corners[0] + corners[2]) * .5f - center).norm() < .001f);
        const auto head = corners[pose.impact.headOnRight ? 1 : 0] - center;
        CHECK((head - pose.direction * head.norm()).norm() < .001f);
    }
}

TEST_CASE("Fallen shadows spread in flight and fade with the body", "[battle][footwork]")
{
    const auto ground = BattleSceneRenderCommon::fallenShadow(0, .5f, 255);
    const auto air = BattleSceneRenderCommon::fallenShadow(45, .5f, 255);
    CHECK(ground.scale == Catch::Approx(.52f));
    CHECK(ground.tint.a == 140);
    CHECK(air.scale > ground.scale);
    CHECK(air.tint.a < ground.tint.a);
    CHECK(BattleSceneRenderCommon::fallenShadow(0, .5f, 128).tint.a == 70);
    CHECK(BattleSceneRenderCommon::fallenShadow(0, .5f, 0).tint.a == 0);
}

TEST_CASE("Mirrored fallen sprites clear a continuous Swarm wall on the painted side", "[battle][footwork][swarm]")
{
    const std::array<FighterRun, 1> runs{{{10, 80, 100}}};
    const auto move = [&](bool flip, float height) {
        const auto bounds = BattleFallenFootprint::classic(100, 21, runs, 0, .5f, flip);
        std::array blocks{bounds.expand({28, -90}, {28, 90})};
        return bounds.resolve(blocks, height, 0);
    };
    const auto offset = move(false, 0);
    CHECK(offset.x < 0);
    CHECK(offset.y == Catch::Approx(offset.x));
    CHECK(move(false, 18).x == Catch::Approx(offset.x * .5f));
    CHECK(move(true, 0).norm() == 0);
}

TEST_CASE("Fallen wall contact uses the painted silhouette and leaves the landing bearing fixed", "[battle][footwork]")
{
    KysChess::BiomeKitScenePlan plan;
    plan.cells.resize(plan.kCellCount);
    const Pointf center{32 * 72, 32 * 72};
    const BattleFallenPose pose({}, {1, -1}, {});
    const BattleFighterProjection classic;
    // Only the head reaches the wall. Empty canvas above the shoulders must not push the body.
    const std::array<KysChess::FighterRun, 3> runs{{{40, 42, 58}, {69, 6, 18}, {10, 82, 94}}};
    std::array<std::byte, 4096> storage;
    std::pmr::monotonic_buffer_resource frame(storage.data(), storage.size(), std::pmr::null_memory_resource());
    std::pmr::vector<BattleFallenFootprint::WallBlock> blocks(&frame);
    const auto move = [&](Pointf p, const BattleFighterProjection& view) {
        return view.fallenWallOffset(plan, p, pose, 100, 80, runs, blocks);
    };
    CHECK(move(center, classic).norm() == 0);
    for (int i = 24; i <= 40; ++i) plan.at(i, 31).paperWallHeight = 36;
    CHECK(classic.fallenWallOffset(plan, center, pose, 100, 80, std::span(runs).first(2), blocks).norm() == 0);
    const auto offset = move(center, classic);
    for (int i = 0; i < 64; ++i) CHECK(move(center, classic).y == offset.y);
    CHECK(offset.y > 0);
    CHECK(offset.x == Catch::Approx(-offset.y));
    CHECK(move(center + offset, classic).norm() < .001f);
    CHECK(move(center + Pointf{0, 0, 36}, classic).norm() == 0);

    const BattleFighterProjection paper{Pointf{0, -400, 200}, {1, 0}};
    const BattleFighterProjection orbit{Pointf{400, 0, 200}, {0, 1}};
    const auto floor = move(center, paper);
    CHECK(floor.norm() > 0);
    CHECK((move(center, orbit) - floor).norm() < .001f);
    CHECK(move(center + floor, paper).norm() < .001f);
    // The simulated center can stop half a tile closer than the visible Paper face.
    const auto edge = center + Pointf{17.5f, -17.5f};
    CHECK((edge + move(edge, paper) - center - floor).norm() < .001f);

    // A continuous second wall cuts off the opposite end. Do not jump the barrier.
    for (int i = 24; i <= 40; ++i) plan.at(i, 33).paperWallHeight = 36;
    CHECK(move(center, classic).norm() == 0);
}

TEST_CASE("A fallen body can clear both walls of an inside corner", "[battle][footwork]")
{
    KysChess::BiomeKitScenePlan plan;
    plan.cells.resize(plan.kCellCount);
    for (int i = 24; i <= 40; ++i)
    {
        plan.at(i, 31).paperWallHeight = 80;
        plan.at(31, i).paperWallHeight = 80;
    }
    const BattleFighterProjection classic;
    const BattleFallenPose pose({}, {-1, -1}, {});
    const std::array<KysChess::FighterRun, 2> runs{{{5, 10, 90}, {75, 10, 90}}};
    const Pointf center{32 * 72, 32 * 72};
    std::pmr::monotonic_buffer_resource frame;
    std::pmr::vector<BattleFallenFootprint::WallBlock> blocks(&frame);
    const auto offset = classic.fallenWallOffset(plan, center, pose, 100, 80, runs, blocks);
    CHECK(offset.y > std::abs(offset.x));
    CHECK(classic.fallenWallOffset(plan, center + offset, pose, 100, 80, runs, blocks).norm() < .001f);
}

TEST_CASE("Camera projection and repeated draws leave stride progress alone", "[battle][footwork]")
{
    const Pointf anchor{340, 570};
    const auto motion = stride(.35f);
    const auto pose = stance();
    const BattleFighterProjection classic;
    CHECK(classic.stepDirection(anchor, {0, 4}).y == Catch::Approx(.5f));
    for (float theta : {0.f, .9f, 1.8f, 3.14f})
    {
        const auto eye = anchor + Pointf{400 * std::cos(theta), 400 * std::sin(theta), 200};
        const Camera camera(eye, anchor, 1280, 720, 60, 8);
        const BattleFighterProjection view{eye, camera.right()};
        const auto dir = view.stepDirection(anchor, view.forward());
        CHECK(dir.x == Catch::Approx(0).margin(.001));
        CHECK(dir.y == Catch::Approx(-.5f).margin(.001));
        CHECK(view.stepDirection(anchor, camera.right()).x == Catch::Approx(1));
        const auto a = BattleFootworkPose::sample(motion, dir, true, pose, {}, 0, 0);
        const auto b = BattleFootworkPose::sample(motion, dir, true, pose, {}, 0, 0);
        CHECK((a.transform({6, -20}) - b.transform({6, -20})).norm() == 0);
    }
}

TEST_CASE("A contact on the leaning upper body hits the same painted edge", "[battle][footwork]")
{
    const auto pose = stance();
    const auto step = BattleFootworkPose::sample(stride(.22f), {1, 0}, true, pose, {}, 25, 100);
    std::vector<FighterRun> runs;
    for (int16_t y = 0; y < 40; ++y) runs.push_back({y, 10, 40});
    const BattleFighterProjection view;
    // Target the center of an opaque row so the nearest point is directly
    // along the shot, with no half-texel correction across its path.
    const auto start = step.transform({-54, -80.5f});
    const auto offset = view.contactOffset(pose, runs, 25, 100, {}, {start.x, 0, -start.y},
        {step.cosine, 0, -step.sine}, &step);
    const auto end = step.transform({-18, -80.5f});
    CHECK(start.x + offset.x == Catch::Approx(end.x).margin(.01));
    CHECK(start.y - offset.z == Catch::Approx(end.y).margin(.01));
}

TEST_CASE("Moving guards share atlas geometry across light passes and clip at the Paper near plane", "[battle][footwork]")
{
    SDL_Texture atlas{};
    atlas.w = atlas.h = 512;
    GroupInfo group;
    group.fighterPoses.push_back(stance());
    TextureWarpper tex;
    tex.group_info_ = &group;
    tex.num_ = 0;
    tex.w = 112;
    tex.h = 140;
    tex.dx = 56;
    tex.dy = 130;
    tex.pixelsPerUnit = 2;
    tex.tex[0] = &atlas;
    tex.tex_rect[0] = {72, 16, 224, 280};
    const auto step = BattleFootworkPose::sample(stride(.35f), {1, 0}, true, stance(), {}, tex.dx, tex.dy);
    BattleFogOfWar fog;
    BattleLightingRenderer renderer;
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;
    const BattleLightingRenderer::ActorBatch batch{vertices, indices, [] { FAIL("Unlit guards must stay batched"); },
        {183, 91, 42, 255}};
    const Pointf origin{2300, 2200};
    const auto draw = [&](const Camera* camera) {
        return renderer.drawFootwork(tex, fog, step, origin, {200, 210}, camera, batch);
    };
    SECTION("Two unchanged draws use identical positions and correctly rebased triangles")
    {
        REQUIRE(draw(nullptr));
        const auto count = vertices.size();
        const auto first = indices;
        REQUIRE(count > 4);
        REQUIRE(draw(nullptr));
        REQUIRE(vertices.size() == 2 * count);
        REQUIRE(indices.size() == 2 * first.size());
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& a = vertices[i];
            const auto& b = vertices[count + i];
            REQUIRE(a.position.x == b.position.x);
            REQUIRE(a.position.y == b.position.y);
            REQUIRE(a.color.r == Catch::Approx(183.f / 255));
        }
        for (std::size_t i = 0; i < first.size(); ++i) REQUIRE(indices[first.size() + i] == count + first[i]);
    }
    SECTION("An oblique near plane cuts only the top of the fighter")
    {
        const Camera camera(origin + Pointf{0, -100, 100}, origin, 1280, 720, 60, 104);
        REQUIRE(draw(&camera));
        REQUIRE_FALSE(vertices.empty());
        for (const auto& vertex : vertices)
        {
            REQUIRE(std::isfinite(vertex.position.x));
            REQUIRE(std::isfinite(vertex.position.y));
            REQUIRE(vertex.tex_coord.x >= 72.f / atlas.w);
            REQUIRE(vertex.tex_coord.x <= 296.f / atlas.w);
            REQUIRE(vertex.tex_coord.y > 16.f / atlas.h);
            REQUIRE(vertex.tex_coord.y <= 296.f / atlas.h);
        }
        const Camera hidden(origin + Pointf{0, -100, 100}, origin, 1280, 720, 60, 200);
        CHECK_FALSE(draw(&hidden));
    }
    SECTION("Only the lifted foot loses contact pressure")
    {
        const auto planted = BattleFootworkPose::sample(stride(0), {1, 0}, true, stance(), {}, tex.dx, tex.dy);
        const auto shadow = BattleSceneRenderCommon::fighterShadow(tex, *tex.fighterPose(), 0, &planted);
        CHECK(shadow.contact.pressure[0] < .5f);
        CHECK(shadow.contact.pressure[1] == 1);
        CHECK(shadow.contact.otherGround.x == Catch::Approx(planted.ground(1).x - planted.ground(0).x));
    }
    SECTION("The two trailing images are dimmer and share the fighter's tint")
    {
        const auto burst = BattleFootworkPose::sample(stride(.5f, true), {1, 0}, true, stance(), {}, tex.dx, tex.dy);
        REQUIRE(renderer.drawFootwork(tex, fog, burst, origin, {200, 210}, nullptr, batch));
        const auto count = vertices.size() / 3;
        REQUIRE(count > 0);
        const auto& farEcho = vertices.front();
        const auto& nearEcho = vertices[count];
        const auto& guard = vertices[count * 2];
        CHECK(farEcho.color.a < nearEcho.color.a);
        CHECK(nearEcho.color.a < guard.color.a);
        CHECK(guard.color.a == 1);
        CHECK(guard.color.r == nearEcho.color.r);
        CHECK(farEcho.position.x < nearEcho.position.x);
        CHECK(nearEcho.position.x < guard.position.x);
    }
}

TEST_CASE("Footwork never folds the lower mesh on a wide, narrow or mirrored stance", "[battle][footwork]")
{
    for (float width : {12.f, 18.f, 32.f, 72.f})
        for (const Pointf dir : {Pointf{1, 0}, Pointf{-.8f, -.85f}, Pointf{0, 1.2f}, Pointf{0, -1.2f}})
            for (int frame = 0; frame < 24; ++frame)
            {
                auto pose = stance(width);
                if (dir.x < 0) pose = mirrorFighterPose(pose);
                const auto body = BattleFootworkPose::sample(stride(frame / 24.f), dir, dir.x >= 0, pose, {}, 0, 0);
                float smallest = 100;
                for (int y = -64; y < 8; y += 8)
                    for (int x = -64; x < 64; x += 8)
                    {
                        const auto a = body.transform({float(x), float(y)});
                        const auto b = body.transform({float(x + 8), float(y)});
                        const auto c = body.transform({float(x + 8), float(y + 8)});
                        const auto d = body.transform({float(x), float(y + 8)});
                        const auto area = [](Pointf a, Pointf b) { return a.x * b.y - a.y * b.x; };
                        smallest = std::min({smallest, area(b - a, c - a), area(c - a, d - a)});
                    }
                CAPTURE(width, dir.x, dir.y, frame);
                REQUIRE(smallest > 0);
            }
}
}
