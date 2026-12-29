#include "ChessExpeditionSummary.h"
#include "ChessNeigong.h"
#include "ChessManagementRules.h"

#include "ChessGameSession.h"
#include "ChessMenuFormatting.h"
#include "ChessPresentationHelpers.h"
#include "ChessRewardLineupModel.h"
#include "ChessUiStyle.h"
#include "UiGeometry.h"
#include "Button.h"
#include "UiScreen.h"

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
    ExpeditionSummary(const ChessGameSession& session, const ChessRewardLineupContext& lineup, UiAction inspectLineup)
        : content_(session.content())
        , lineup_(lineup)
        , achievement_(std::format("{} 項挑戰全勝", session.content().balance().challenges.size()))
        , talent_(std::format("{} · 棋手 {} 級", chessTalentName(session.state().talent), session.state().level + 1))
        , difficulty_(session.content().difficulty())
    {
        for (const auto& skill : session.content().neigong())
            if (session.state().obtainedNeigongIds.contains(skill.magicId)) neigong_.push_back(&skill);
        setFrame({0, 0, 1280, 720});
        setFocusNavigation(UiFocusDirection::Spatial);
        onBack(resultAction(false));
        auto* back = addChild<Button>("返回整備", UiRect{1080, 28, 160, 48}, Type::body, true, Icon::Left);
        back->onClick(backAction());
        back->focus();
        auto* replay = addChild<Button>("再戰遠征", UiRect{916, 28, 152, 48}, Type::body, false, Icon::Expedition);
        replay->onClick(resultAction(true));
        replay->setEnabled(ChessManagementRules::deploymentReadiness(session.state(), session.content()) == ChessRuleErrorCode::None);
        addChild<Button>("陣容詳情", inspectFrame, Type::body, false, Icon::Formation)->onClick(std::move(inspectLineup));
    }

private:
    static constexpr UiRect inspectFrame{752, 28, 152, 48};
    static constexpr UiRect sheet{236, 16, 1028, 688};
    static constexpr UiRect roster{260, 92, 980, 300};
    static constexpr UiRect synergies{260, 432, 980, 96};
    static constexpr UiRect skills{260, 568, 980, 120};

    void heading(const std::string& title, int count, int y, int right) const
    {
        const auto caption = std::format("{}  {}", title, count);
        label(caption, Type::sectionTitle, roster.x, y, gold, 200);
        const int start = roster.x + Font::getTextDrawSize(caption) * Type::sectionTitle / 2 + 16;
        UIRenderer::getInstance()->fillColor(line, start, y + 12, right - start, 1);
    }

    void drawUnits() const
    {
        const auto& units = lineup_.deployed;
        heading("出戰", static_cast<int>(units.size()), 40, inspectFrame.x - 20);
        if (units.empty()) label("無", Type::body, roster.x, roster.y, muted, 100);
        for (int i = 0; i < static_cast<int>(units.size()); ++i)
        {
            const auto& unit = units[i];
            const auto cell = UiGeometry::gridCell(roster, i, 4, 3);
            asset("head", unit.headId, {cell.x + 2, cell.y, 70, 70});
            controlLabel({cell.x - 4, cell.y + 70, 82, 22}, chessStars(unit.star), Type::metadata, gold);
            label(unit.name, Type::body, cell.x + 82, cell.y + 4, chessPieceTierColor(unit.cost), cell.w - 88);
            int y = cell.y + 30;
            const auto equipment = [&](int itemId, const std::string& name) {
                if (itemId < 0) return;
                asset("item", content_.itemIconId(itemId), {cell.x + 82, y, 25, 25});
                label(name, Type::metadata, cell.x + 114, y + 4, ink, cell.w - 118);
                y += 28;
            };
            equipment(unit.weaponItemId, unit.weaponName);
            equipment(unit.armorItemId, unit.armorName);
        }
    }

    void drawSynergies() const
    {
        // Preparation sorts active synergies first. The drawer also shows inactive ones.
        const int count = int(std::ranges::count(lineup_.synergies, true, &ChessRewardLineupSynergy::active));
        heading("啟動羈絆", count, synergies.y - 34, synergies.x + synergies.w);
        if (!count) label("無", Type::body, synergies.x, synergies.y + 10, muted, 100);
        // Large custom formations keep every crest visible. The drawer has full details.
        const bool iconsOnly = count > 14;
        const int rows = count <= 7 ? 1 : 2;
        const int columns = std::max(5, (count + rows - 1) / rows);
        for (int i = 0; i < count; ++i)
        {
            const auto& combo = lineup_.synergies[i];
            auto cell = UiGeometry::gridCell(synergies, i, columns, rows);
            cell.y += (cell.h - 48) / 2;
            asset("chess-synergies", combo.iconId, {cell.x, cell.y + 2, std::min(cell.w, 42), 42});
            if (iconsOnly) continue;
            label(combo.name, Type::body, cell.x + 50, cell.y + 2, ink, cell.w - 50);
            label(combo.count, Type::metadata, cell.x + 50, cell.y + 25, positive, cell.w - 50);
        }
    }

    void drawNeigong() const
    {
        const int count = static_cast<int>(neigong_.size());
        heading("內功", count, skills.y - 34, skills.x + skills.w);
        if (!count) label("無", Type::body, skills.x, skills.y + 10, muted, 100);
        const int columns = std::max(5, (count + 2) / 3);
        for (int i = 0; i < count; ++i)
        {
            const auto& skill = *neigong_[i];
            const auto cell = UiGeometry::gridCell(skills, i, columns, 3);
            const bool names = cell.w >= 44 + 6 * Type::metadata;
            const int side = std::min(cell.w, 36);
            const int x = names ? cell.x : cell.x + (cell.w - side) / 2;
            asset("chess-magic-icons", skill.iconId, {x, cell.y + (cell.h - side) / 2, side, side});
            if (names)
                label(skill.name, Type::metadata, cell.x + 43, cell.y + 12, chessRewardTierColor(skill.tier), cell.w - 44);
        }
    }

    void draw() override
    {
        auto* renderer = UIRenderer::getInstance();
        renderer->fillColor({12, 23, 24, 255}, 0, 0, 1280, 720);
        asset("chess_ui", 6, {-1, -1, 1282, 722});
        panel(sheet.x, sheet.y, sheet.w, sheet.h, {12, 16, 17, 166});
        const auto inscription = [](const std::string& text, int size, int y, Color color) {
            controlLabel({1, y + 2, sheet.x, size}, text, size, {17, 23, 19, 255});
            controlLabel({0, y, sheet.x, size}, text, size, color);
        };
        inscription("遠征大捷", 40, 34, gold);
        inscription(achievement_, Type::body, 86, ink);
        const Color difficultyColor = difficulty_ == Difficulty::Hard ? negative : difficulty_ == Difficulty::Easy ? positive : gold;
        controlLabel({0, 578, sheet.x, 48}, chessDifficultyDisplayName(difficulty_), Type::sectionTitle, difficultyColor,
            Icon::Victory, gold, 34);
        controlLabel({0, 632, sheet.x, 32}, talent_, Type::body, ink);
        drawUnits();
        drawSynergies();
        drawNeigong();
    }

    const ChessGameContent& content_;
    const ChessRewardLineupContext& lineup_;
    std::vector<const NeigongDef*> neigong_;
    std::string achievement_;
    std::string talent_;
    Difficulty difficulty_;
};
}

UiTask<bool> showChessExpeditionSummary(UiFlow& ui, const ChessGameSession& session,
    const ChessRewardLineupContext& lineup, UiAction inspectLineup)
{
    ExpeditionSummary screen(session, lineup, std::move(inspectLineup));
    co_return co_await ui.run(screen);
}
}
