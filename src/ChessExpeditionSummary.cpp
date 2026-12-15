#include "ChessExpeditionSummary.h"

#include "ChessGameSession.h"
#include "ChessMenuFormatting.h"
#include "ChessPresentationHelpers.h"
#include "ChessRewardLineupModel.h"
#include "ChessUiStyle.h"
#include "UiGeometry.h"
#include "UiRegion.h"
#include "UiScreen.h"
#include "UiScrollArea.h"

#include <algorithm>
#include <format>

namespace KysChess
{
namespace
{
using namespace ChessUiStyle;

class ExpeditionSummary final : public UiScreen<bool>
{
public:
    ExpeditionSummary(const ChessGameSession& session, UiAction inspectLineup)
        : lineup_(buildChessRewardLineupContext(session.state(), session.content()))
        , achievement_(std::format("全部 {} 項挑戰已完成", session.content().balance().challenges.size()))
        , talent_(std::format("{} · 棋手 {} 級", chessTalentName(session.state().talent), session.state().level + 1))
        , difficulty_(session.content().difficulty())
    {
        std::erase_if(lineup_.synergies, [](const auto& synergy) { return !synergy.active; });
        setSize(1280, 720);
        setFocusNavigation(UiFocusDirection::Spatial);
        onBack(resultAction(false));
        back_ = addChild<UiRegion>(UiRect{1080, 46, 160, 48});
        back_->onClick(resultAction(false));
        replay_ = addChild<UiRegion>(UiRect{916, 46, 152, 48});
        replay_->onClick(resultAction(true));
        replay_->setEnabled(ChessManagementRules::deploymentReadiness(session.state(), session.content()) == ChessRuleErrorCode::None);
        inspect_ = addChild<UiRegion>(UiRect{752, 46, 152, 48});
        inspect_->onClick(std::move(inspectLineup));
        scroll_ = addChild<UiScrollArea>(UiScrollArea::Keys::Vertical);
        back_->focus();
    }

private:
    static constexpr UiRect viewport{40, 156, 1180, 528};
    static constexpr int unitsPerRow = 10;
    static constexpr int combosPerRow = 6;
    static constexpr int unitHeight = 140;
    static constexpr int comboHeight = 52;

    void layout() override
    {
        const auto height = [](int count, int columns, int rowHeight) {
            return count ? ((count + columns - 1) / columns) * rowHeight : 64;
        };
        UiRect body = viewport;
        deployed_ = UiGeometry::takeTop(body, height(static_cast<int>(lineup_.deployed.size()), unitsPerRow, unitHeight), 36);
        bench_ = UiGeometry::takeTop(body, height(static_cast<int>(lineup_.bench.size()), unitsPerRow, unitHeight), 36);
        combos_ = UiGeometry::takeTop(body, height(static_cast<int>(lineup_.synergies.size()), combosPerRow, comboHeight));
        scroll_->layout(viewport, {viewport.w, body.y - viewport.y});
        scroll_->setEnabled(scroll_->maximum().y > 0);
    }

    bool onNavigate(UiNavigation navigation) override
    {
        return scroll_->enabled() && scroll_->scroll(navigation);
    }

    UiRect section(UiRect area, const std::string& title, int count) const
    {
        const bool first = area.y == viewport.y;
        area.y -= static_cast<int>(scroll_->offset().y);
        if (!first)
            UIRenderer::getInstance()->fillColor(line, area.x, area.y - 18, area.w, 1);
        label(title, Type::sectionTitle, area.x, area.y + 6, gold, 112);
        label(std::to_string(count), Type::body, area.x, area.y + 36, muted, 112);
        const auto grid = UiGeometry::takeRight(area, area.w - 120);
        if (!count) label("無", Type::body, grid.x + 16, grid.y + 20, muted, 100);
        return grid;
    }

    void drawUnits(UiRect area, const std::string& title, const std::vector<ChessRewardLineupUnit>& units) const
    {
        const auto grid = section(area, title, static_cast<int>(units.size()));
        for (int i = 0; i < static_cast<int>(units.size()); ++i)
        {
            const auto& unit = units[i];
            const auto cell = UiGeometry::gridCell(grid, i, unitsPerRow, grid.h / unitHeight);
            asset("head", unit.headId, {cell.x + (cell.w - 88) / 2, cell.y, 88, 88});
            controlLabel({cell.x, cell.y + 90, cell.w, 26}, unit.name, Type::body, chessPieceTierColor(unit.cost));
            controlLabel({cell.x, cell.y + 116, cell.w, 24}, chessStars(unit.star), Type::metadata, gold);
        }
    }

    void draw() override
    {
        auto* renderer = UIRenderer::getInstance();
        renderer->fillColor(canvasScrim, 0, 0, 1280, 720);
        panel(16, 16, 1248, 108);
        asset("chess-preparation", iconId(Icon::Victory), {40, 38, 64, 64}, false, gold);
        label("遠征大捷", 32, 124, 34, gold, 230);
        label(achievement_, Type::body, 124, 80, ink, 230);
        const Color difficultyColor = difficulty_ == Difficulty::Hard ? negative : difficulty_ == Difficulty::Easy ? positive : gold;
        label(chessDifficultyDisplayName(difficulty_), Type::sectionTitle, 388, 40, difficultyColor, 320);
        label(talent_, Type::body, 388, 80, ink, 320);
        controlButton(inspect_->bounds(), "陣容詳情", Type::body, inspect_->interaction(), Icon::Formation);
        controlButton(replay_->bounds(), "再戰遠征", Type::body, replay_->interaction(), Icon::Expedition);
        auto state = back_->interaction();
        state.primary = true;
        controlButton(back_->bounds(), "返回整備", Type::body, state, Icon::Left);

        panel(16, 136, 1248, 568);
        renderer->pushClip(viewport);
        drawUnits(deployed_, "出戰", lineup_.deployed);
        drawUnits(bench_, "候補", lineup_.bench);
        const auto grid = section(combos_, "啟動羈絆", static_cast<int>(lineup_.synergies.size()));
        for (int i = 0; i < static_cast<int>(lineup_.synergies.size()); ++i)
        {
            const auto& combo = lineup_.synergies[i];
            const auto cell = UiGeometry::gridCell(grid, i, combosPerRow, grid.h / comboHeight);
            asset("chess-synergies", combo.iconId, {cell.x + 8, cell.y + 4, 44, 44});
            label(combo.name, Type::body, cell.x + 60, cell.y + 4, ink, cell.w - 64);
            label(combo.count, Type::metadata, cell.x + 60, cell.y + 29, positive, cell.w - 64);
        }
        renderer->popClip();
        scroll_->drawScrollbars();
    }

    ChessRewardLineupContext lineup_;
    std::string achievement_;
    std::string talent_;
    Difficulty difficulty_;
    UiRegion* back_;
    UiRegion* replay_;
    UiRegion* inspect_;
    UiScrollArea* scroll_;
    UiRect deployed_{}, bench_{}, combos_{};
};
}

UiTask<bool> showChessExpeditionSummary(UiFlow& ui, const ChessGameSession& session, UiAction inspectLineup)
{
    ExpeditionSummary screen(session, std::move(inspectLineup));
    co_return co_await ui.run(screen);
}
}
