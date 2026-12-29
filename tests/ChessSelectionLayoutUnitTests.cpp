#include "ChessOfflineBattleScreen.h"
#include "ChessSelectionLayout.h"
#include "UiFocus.h"
#include "UiGeometry.h"

#include "UiPages.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

using namespace KysChess;

TEST_CASE("Rectangle sections leave the body between header and reserved actions", "[ui][layout]")
{
    auto body = UiGeometry::inset({ 10, 20, 300, 400 }, 12);
    CHECK(body == UiRect{ 22, 32, 276, 376 });
    const auto footer = UiGeometry::takeBottom(body, 44, 12);
    const auto header = UiGeometry::takeTop(body, 78, 12);
    CHECK(footer == UiRect{ 22, 364, 276, 44 });
    CHECK(header == UiRect{ 22, 32, 276, 78 });
    CHECK(body == UiRect{ 22, 122, 276, 230 });
    const auto row = UiGeometry::takeTop(body, 24);
    CHECK(row.y == 122);
    CHECK(body.y == 146);
    CHECK(body.y + body.h == footer.y - 12);

    body = UiGeometry::inset({ 10, 20, 300, 400 }, 12, 8);
    const auto sidebar = UiGeometry::takeRight(body, 60, 8);
    CHECK(sidebar == UiRect{ 238, 28, 60, 384 });
    CHECK(body.x + body.w + 8 == sidebar.x);
    CHECK(body.y == sidebar.y);
    CHECK(body.h == sidebar.h);
}

TEST_CASE("Equal grid cells preserve gaps and leave integer rounding at the trailing edges", "[ui][layout]")
{
    const UiRect frame{ 10, 20, 102, 62 };
    const auto first = UiGeometry::gridCell(frame, 0, 3, 2, { 4, 3 });
    const auto next = UiGeometry::gridCell(frame, 1, 3, 2, { 4, 3 });
    const auto last = UiGeometry::gridCell(frame, 5, 3, 2, { 4, 3 });
    CHECK(first.x == frame.x);
    CHECK(first.y == frame.y);
    CHECK(next.x == first.x + first.w + 4);
    CHECK(last.y == first.y + first.h + 3);
    CHECK(last.w == first.w);
    CHECK(last.h == first.h);
    CHECK(last.x + last.w <= frame.x + frame.w);
    CHECK(last.y + last.h <= frame.y + frame.h);
}

TEST_CASE("UI rectangles use half-open hit bounds and clip without SDL", "[ui][layout]")
{
    const UiRect frame{ 10, 20, 30, 40 };
    CHECK(frame.contains({ 10, 20 }));
    CHECK(frame.contains({ 39.5f, 59.5f }));
    CHECK_FALSE(frame.contains({ 40, 30 }));
    CHECK_FALSE(frame.contains({ 20, 60 }));
    const UiFloatRect thumb{ 10.5f, 20.5f, 30, 40 };
    CHECK_FALSE(thumb.contains({ 10, 21 }));
    CHECK(thumb.contains({ 10.5f, 20.5f }));
    CHECK(UiGeometry::intersection(frame, { 20, 10, 30, 30 }) == UiRect{ 20, 20, 20, 20 });
    CHECK_FALSE(UiGeometry::intersection(frame, { 40, 20, 20, 20 }));
    CHECK_FALSE(UiGeometry::intersection(frame, { 20, 30, 0, 10 }));
}

TEST_CASE("Table columns share boundaries across headings and variable-height rows", "[ui][layout]")
{
    constexpr UiGeometry::TableColumns<4> columns{ { 0, 90, 160, 320 } };
    const auto heading = columns.cell({ 12, 20, 320, 24 }, 1);
    const auto row = columns.cell({ 12, 80, 320, 58 }, 1);
    CHECK(heading == UiRect{ 102, 20, 70, 24 });
    CHECK(row == UiRect{ 102, 80, 70, 58 });
    CHECK(columns.cell({ 12, 80, 320, 58 }, 2).x == row.x + row.w);
}

TEST_CASE("Anchored panels prefer their side, flip when needed, and clamp to the canvas", "[ui][layout]")
{
    using namespace UiGeometry;
    const UiRect canvas{ 12, 12, 1256, 696 };
    const UiSize size{ 200, 100 };
    CHECK(placeNear({ 300, 300, 60, 40 }, size, canvas) == UiRect{ 300, 192, 200, 100 });
    CHECK(placeNear({ 300, 30, 60, 40 }, size, canvas) == UiRect{ 300, 78, 200, 100 });
    CHECK(placeNear({ 300, 650, 60, 40 }, size, canvas, Side::Below) == UiRect{ 300, 542, 200, 100 });
    CHECK(placeNear({ 1200, 300, 60, 40 }, size, canvas).x == 1068);
    CHECK(placeNear({ 300, 300, 60, 40 }, size, canvas, Side::Above, Alignment::Center).x == 230);
    CHECK(placeNear({ 300, 300, 60, 40 }, size, canvas, Side::Left, Alignment::Center) == UiRect{ 92, 270, 200, 100 });
    CHECK(placeNear({ 20, 300, 60, 40 }, size, canvas, Side::Left).x == 88);
    CHECK(placeNear({ 1200, 300, 60, 40 }, size, canvas, Side::Right).x == 992);
    // 兩側都放不下時仍保留量測尺寸，只限制原點；呼叫端負責內容捲動。
    CHECK(placeNear({ 20, 20, 20, 20 }, { 400, 200 }, { 12, 12, 300, 100 }) == UiRect{ 12, 12, 400, 200 });
}

TEST_CASE("Selection grids share card geometry across input and rendering", "[chess][ui][layout]")
{
    using enum ChessSelectionLayout;
    CHECK(chessSelectionGrid(Catalogue).columns == 4);
    CHECK(chessSelectionGrid(Catalogue).scrollable);
    const auto rewards = chessSelectionGrid(ItemReward);
    CHECK(rewards.columns == 4);
    CHECK(rewards.scrollable);
    CHECK(rewards.rowStep > chessSelectionGrid(Catalogue).rowStep);
    CHECK(2 * rewards.rowStep - rewards.gap.h <= 560 - 70 - 16);
    const auto single = chessSelectionGrid(ItemReward, false, 3);
    CHECK(single.columns == 3);
    CHECK(single.rowStep > rewards.rowStep);
    CHECK(single.rowStep - single.gap.h <= 560 - 70 - 16);
    CHECK(chessSelectionGrid(ItemReward, false, 5).rowStep == rewards.rowStep);
    CHECK(chessSelectionGrid(ShortChoice, false, 2).columns == 2);
    CHECK(chessSelectionGrid(Overview).scrollable);
    CHECK(chessSelectionGrid(Overview).rowStep == 50);
    CHECK(chessSelectionGrid(Overview, true).rowStep == 60);
    CHECK(chessSelectionGrid(Talent).columns == 1);
    CHECK(chessSelectionGrid(Talent).scrollable);
    CHECK(6 * chessSelectionGrid(Talent).rowStep - chessSelectionGrid(Talent).gap.h <= 600);
    CHECK(chessSelectionGrid(ShortChoice).columns == 3);
    CHECK_FALSE(chessSelectionGrid(ShortChoice).scrollable);
}

TEST_CASE("Internal skill rewards and catalogue pages keep every filtered choice addressable", "[chess][ui][layout]")
{
    const bool browse = GENERATE(false, true);
    const int perPage = chessNeigongPageSize(browse);
    CHECK(perPage == (browse ? 20 : 10));
    const auto panel = chessSelectionCatalogueFrame(ChessSelectionLayout::Neigong, browse);
    CHECK(panel.contains({40, 260}));
    CHECK(panel.contains({720, 680}) == browse);
    for (int count = 1; count <= 4 * perPage + 1; ++count)
    {
        UiPages pages;
        pages.layout(count, perPage, UiPages::Fill::Balanced);
        CHECK(pages.count() == (count + perPage - 1) / perPage);
        CHECK(pages.largestPageSize() <= perPage);
        int seen = 0;
        do
        {
            const int choices = pages.end() - pages.first();
            CHECK(choices >= pages.largestPageSize() - 1);
            CHECK(choices <= pages.largestPageSize());
            const int slots = chessNeigongGridSlots(pages);
            CHECK(slots >= choices);
            const auto grid = chessSelectionGrid(ChessSelectionLayout::Neigong, browse, slots);
            CHECK_FALSE(grid.scrollable);
            CHECK(grid.columns <= 6);
            const int rows = (slots + grid.columns - 1) / grid.columns;
            CHECK(rows == (slots <= 6 ? 1 : (slots + 4) / 5));
            CHECK(rows * grid.rowStep - grid.gap.h <= panel.h - 70 - 16);
            CHECK(pages.first() == seen);
            const int page = pages.index();
            for (int i = seen; i < seen + choices; ++i)
            {
                pages.reveal(i);
                REQUIRE(pages.index() == page);
            }
            seen += choices;
        } while (pages.turn(1));
        CHECK(seen == count);
    }
}

TEST_CASE("Internal skill paging keeps choices together and keyboard focus in the same slot", "[chess][ui][layout]")
{
    UiPages pages;
    pages.layout(41, chessNeigongPageSize(true), UiPages::Fill::Balanced);
    CHECK(pages.caption() == "1 / 3");
    CHECK(pages.end() == 14);
    CHECK(pages.pageTarget(3, 1) == 17);
    CHECK(pages.pageTarget(3, -1) == 0);
    pages.reveal(17);
    CHECK(pages.pageTarget(17, -1) == 3);
    CHECK(pages.pageTarget(17, 1) == 31);
    CHECK(pages.pageTarget(27, 1) == 40);
    pages.reveal(40);
    CHECK(pages.first() == 28);
    CHECK(pages.pageTarget(40, 1) == 40);
    CHECK(pages.pageTarget(40, -1) == 26);

    pages.layout(11, chessNeigongPageSize(false), UiPages::Fill::Balanced);
    CHECK(pages.first() == 6);
    CHECK(pages.end() == 11);
    pages.layout(4, chessNeigongPageSize(false), UiPages::Fill::Balanced);
    CHECK(pages.first() == 0);
    CHECK(pages.end() == 4);
    pages.layout(0, chessNeigongPageSize(true), UiPages::Fill::Balanced);
    CHECK(pages.first() == pages.end());
    CHECK(pages.count() == 1);
}

TEST_CASE("Paging stops at both ends and clamps after the last item disappears", "[ui][layout][preparation]")
{
    UiPages pages;
    pages.layout(0, 5);
    CHECK(pages.caption() == "1 / 1");
    CHECK(pages.first() == pages.end());
    CHECK_FALSE(pages.canTurn(1));
    pages.layout(11, 5);
    pages.turn(-1);
    CHECK(pages.index() == 0);
    pages.turn(1);
    CHECK(pages.first() == 5);
    CHECK(pages.end() == 10);
    pages.reveal(10);
    pages.turn(1);
    CHECK(pages.caption() == "3 / 3");
    CHECK(pages.first() == 10);
    CHECK(pages.end() == 11);
    pages.layout(10, 5);
    CHECK(pages.caption() == "2 / 2");
    pages.turn(-1);
    CHECK(pages.index() == 0);
    CHECK_FALSE(pages.canTurn(-1));
}

TEST_CASE("ChessSelectionLayout_KeyboardFocusWrapsWithoutChangingSelection", "[chess][ui]")
{
    const int selected = 0;
    int focused = 0;
    focused = nextUiFocus(focused, 3);
    CHECK(focused == 1);
    CHECK(selected == 0);
    focused = nextUiFocus(focused, 3);
    CHECK(focused == 2);
    CHECK(nextUiFocus(focused, 3) == 0);
    CHECK(nextUiFocus(0, 3, -1) == 2);
}

TEST_CASE("ChessSelectionLayout_HeaderNoteFollowsTitleAndRespectsBackButton", "[chess][ui]")
{
    CHECK(chessSelectionHeaderNoteBounds(274, false) == UiRect{298, 34, 950, 16});
    CHECK(chessSelectionHeaderNoteBounds(120, true) == UiRect{144, 34, 920, 16});
    CHECK(chessSelectionHeaderNoteBounds(1100, true).w == 0);
}

TEST_CASE("ChessSelectionLayout_OverviewTitleFitsInsideOwningPanel", "[chess][ui]")
{
    // Middle panel in non-browse mode spans 304..840; title starts at 388.
    CHECK(388 + chessSelectionOverviewTitleWidth(536) <= 840 - 16);
    // Narrowed panel during browse inspection spans 304..580; title starts at 388.
    CHECK(388 + chessSelectionOverviewTitleWidth(276) <= 580 - 16);
    // Full browse panel spans 304..1264 with badge starting at 900.
    CHECK(388 + chessSelectionOverviewTitleWidth(960) < 900);
}

TEST_CASE("Offline battle layout keeps panels, controls, and slots non-overlapping", "[chess][ui][layout]")
{
    namespace Layout = ChessOfflineBattleLayout;
    const UiRect canvas{ 0, 0, 1280, 720 };
    const auto inside = [](UiRect inner, UiRect outer) {
        return inner.x >= outer.x && inner.y >= outer.y
            && inner.x + inner.w <= outer.x + outer.w
            && inner.y + inner.h <= outer.y + outer.h;
    };

    CHECK(inside(Layout::header, canvas));
    CHECK(inside(Layout::teamPanel(0), canvas));
    CHECK(inside(Layout::teamPanel(1), canvas));
    CHECK(inside(Layout::seedBar, canvas));
    CHECK(inside(Layout::footer, canvas));
    CHECK_FALSE(UiGeometry::intersection(Layout::teamPanel(0), Layout::teamPanel(1)));
    CHECK_FALSE(UiGeometry::intersection(Layout::teamPanel(0), Layout::vsBadge));
    CHECK_FALSE(UiGeometry::intersection(Layout::teamPanel(1), Layout::vsBadge));
    CHECK(Layout::seedBar.y >= Layout::teamPanel(0).y + Layout::teamPanel(0).h + 12);
    CHECK(Layout::footer.y >= Layout::seedBar.y + Layout::seedBar.h + 12);

    CHECK(inside(Layout::backButton, Layout::header));
    for (int i = 0; i < 3; ++i)
    {
        CHECK(Layout::seedButton(i).x + Layout::seedButton(i).w <= Layout::seedButton(i + 1).x);
    }
    for (int i = 0; i < 2; ++i)
    {
        CHECK(Layout::footerButton(i).x + Layout::footerButton(i).w <= Layout::footerButton(i + 1).x);
    }
    CHECK(inside(Layout::seedButton(3), Layout::seedBar));
    CHECK(inside(Layout::footerButton(2), Layout::footer));

    const auto home = Layout::formationFrames(ChessPvpMapLayout::localFormation(), 0);
    const auto away = Layout::formationFrames(ChessPvpMapLayout::opponentFormation(), 1);
    CHECK(home[0].x > home[7].x); // Local front line is on the right.
    CHECK(away[0].x < away[7].x); // Opponent front line is on the left.

    for (int side = 0; side < 2; ++side)
    {
        const auto& frames = side == 0 ? home : away;
        const auto board = Layout::board(side);
        for (int i = 0; i < kChessFormationSlotCount; ++i)
        {
            CHECK(inside(frames[i], board));
            for (int j = i + 1; j < kChessFormationSlotCount; ++j)
                CHECK_FALSE(UiGeometry::intersection(frames[i], frames[j]));
        }
    }

    const UiPoint slot4Center{ home[4].x + home[4].w / 2.0f, home[4].y + home[4].h / 2.0f };
    CHECK(Layout::dropTargetSlot(home, slot4Center, 0) == 4);
    CHECK(Layout::dropTargetSlot(home, slot4Center, 4) == -1);
    CHECK(Layout::dropTargetSlot(home, { 0, 0 }, 0) == -1);
}
