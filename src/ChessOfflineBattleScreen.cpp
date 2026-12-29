#include "ChessOfflineBattleScreen.h"

#include "Button.h"
#include "ChessCatalogQueries.h"
#include "ChessCharacterPresentation.h"
#include "ChessCharacterUi.h"
#include "ChessGameSession.h"
#include "ChessMenuFormatting.h"
#include "ChessNeigong.h"
#include "ChessPresentationHelpers.h"
#include "ChessRoleDefinition.h"
#include "ChessSelectionScreen.h"
#include "ChessStandaloneBattle.h"
#include "ChessTalent.h"
#include "InputBox.h"
#include "UiFlow.h"
#include "UiRegion.h"

#include <SDL3/SDL.h>
#include <boost/algorithm/string/trim.hpp>

#include <algorithm>
#include <cassert>
#include <charconv>
#include <chrono>
#include <format>
#include <limits>
#include <memory>
#include <utility>

namespace KysChess
{
namespace
{
using namespace ChessUiStyle;
namespace Layout = ChessOfflineBattleLayout;

std::uint32_t nextPvpBattleSeed()
{
    static std::uint32_t previous = static_cast<std::uint32_t>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
    return ++previous;
}

void drawRightText(const std::string& text, int size, int rightX, int y, Color color)
{
    Font::getInstance()->draw(text, size, rightX - displayTextAdvance(text, size), y, color);
}

void drawPill(UiRect frame, const std::string& text, int size, Color fillColor, Color textColor,
    std::optional<Color> borderColor = std::nullopt)
{
    panel(frame, fillColor);
    if (borderColor)
    {
        UIRenderer::getInstance()->drawRoundedRect(
            *borderColor, frame.x, frame.y, frame.w, frame.h, Spacing::controlCorner);
    }
    controlLabel(frame, text, size, textColor);
}

} // namespace

namespace ChessOfflineBattleLayout
{
SlotFrames formationFrames(const std::array<Point, kChessFormationSlotCount>& positions, int side)
{
    const auto area = board(side);
    const auto [x0, x1] = std::ranges::minmax(positions, {}, &Point::x);
    const auto [y0, y1] = std::ranges::minmax(positions, {}, &Point::y);
    const int spanX = area.w - 2 * boardPadding - slotWidth;
    const int spanY = area.h - 2 * boardPadding - slotHeight;
    SlotFrames frames;
    for (int i = 0; i < kChessFormationSlotCount; ++i)
    {
        const auto& p = positions[i];
        frames[i] = {
            area.x + boardPadding + (p.x - x0.x) * spanX / (x1.x - x0.x),
            area.y + boardPadding + (p.y - y0.y) * spanY / (y1.y - y0.y),
            slotWidth,
            slotHeight,
        };
    }
    return frames;
}

int dropTargetSlot(const SlotFrames& frames, UiPoint point, int sourceSlot)
{
    for (int i = 0; i < kChessFormationSlotCount; ++i)
    {
        if (i != sourceSlot && frames[i].contains(point)) return i;
    }
    return -1;
}
} // namespace ChessOfflineBattleLayout

class ChessOfflineBattleScreen::LocalSlotRegion final : public UiRegion
{
public:
    LocalSlotRegion(ChessOfflineBattleScreen& screen, int slot, UiRect frame)
        : UiRegion(frame), screen_(screen), slot_(slot) {}

    PointerResult onPointerEvent(const PointerEvent& event) override
    {
        return screen_.handleLocalSlotPointer(event, slot_);
    }

private:
    ChessOfflineBattleScreen& screen_;
    int slot_;
};

ChessOfflineBattleScreen::ChessOfflineBattleScreen(
    const ChessGameSession& session, UiFlow& ui, ChessOfflineBattleCallbacks callbacks)
    : session_(session)
    , ui_(ui)
    , callbacks_(std::move(callbacks))
    , local_(extractChessPvpComposition(session))
    , seed_(nextPvpBattleSeed())
    , home_(Layout::formationFrames(ChessPvpMapLayout::localFormation(), 0))
    , away_(Layout::formationFrames(ChessPvpMapLayout::opponentFormation(), 1))
{
    setFocusNavigation(UiFocusDirection::Spatial);
    buildControls();
    rebuildPreview();
    refreshPrefetch();
    refreshTeamControls();
    onBack([this] {
        if (std::exchange(dragCancelled_, false)) return;
        if (drag_)
        {
            drag_.reset();
            return;
        }
        if (std::exchange(selected_, -1) < 0) complete(false);
    });
}

void ChessOfflineBattleScreen::buildControls()
{
    for (int i = 0; i < kChessFormationSlotCount; ++i)
    {
        auto* slot = addChild<LocalSlotRegion>(*this, i, home_[i]);
        slot->onClick([this, i]() -> UiTask<> {
            if (selected_ < 0)
            {
                if (local_.formationSlots[i] >= 0) selected_ = i;
                co_return;
            }
            const int from = std::exchange(selected_, -1);
            if (from != i) co_await callbacks_.swap(from, i);
        });
        localSlots_[i] = slot;
    }

    for (int i = 0; i < kChessFormationSlotCount; ++i)
    {
        auto* slot = addChild<UiRegion>(away_[i]);
        slot->onClick([this, i] { return inspectPiece(1, i); });
        opponentSlots_[i] = slot;
        for (int eq = 0; eq < 2; ++eq)
        {
            auto* item = addChild<UiRegion>(Layout::slotEquipment(away_[i], eq));
            item->onClick([this, i, eq] { return inspectPiece(1, i, eq); });
            opponentEquipment_[i][eq] = item;
        }
    }

    for (int side = 0; side < 2; ++side)
    {
        auto& team = teams_[side];
        team.neigongButton = addChild<Button>("內功", Layout::neigongButton(side), Type::metadata, false, Icon::Book);
        team.neigongButton->onClick([this, side] { return showNeigong(side); });

        for (int i = 0; i < Layout::synergiesPerPage; ++i)
        {
            auto* badge = addChild<UiRegion>(Layout::synergyBadge(side, i));
            badge->onClick([this, side, i]() -> UiTask<> {
                const auto list = synergiesFor(side);
                const int index = teams_[side].firstSynergy + i;
                if (index >= static_cast<int>(list.size())) co_return;
                co_await showChessComboOverview(ui_, comboSource(side), list[index].comboId);
            });
            team.synergyButtons.push_back(badge);
        }

        team.synergyPager = addChild<Button>("", Layout::synergyPager(side), Type::metadata, false, Icon::Right);
        team.synergyPager->onClick([this, side] {
            auto& state = teams_[side];
            const int count = static_cast<int>(synergiesFor(side).size());
            state.firstSynergy += Layout::synergiesPerPage;
            if (state.firstSynergy >= count) state.firstSynergy = 0;
            refreshTeamControls();
        });
    }

    emptyImport_ = addChild<Button>("匯入對手存檔", Layout::emptyImportButton(), Type::body, false, Icon::Load);
    emptyImport_->action = true;
    localInspect_ = addChild<Button>("檢視詳情", Layout::localInspectButton(), Type::metadata, false, Icon::Eye);
    localInspect_->onClick([this]() -> UiTask<> {
        if (selected_ >= 0) co_await inspectPiece(0, selected_);
    });

    const auto addSeedButton = [&](int index, const char* title, Icon symbol, UiAction action) {
        auto* btn = addChild<Button>(title, Layout::seedButton(index), Type::body, false, symbol);
        btn->onClick(std::move(action));
    };
    addSeedButton(0, "編輯種子", Icon::Sliders, [this]() -> UiTask<> {
        InputBox input(std::format("目前種子 {}，請輸入新的戰鬥種子：", seed_), 26);
        if (auto value = co_await ui_.run(input)) co_await setSeed(std::move(*value), "已更新戰鬥種子");
    });
    addSeedButton(1, "複製種子", Icon::Link, [this]() -> UiTask<> {
        if (SDL_SetClipboardText(std::to_string(seed_).c_str())) setStatus("已複製戰鬥種子");
        else co_await showChessMessage(ui_, std::format("無法複製戰鬥種子：{}", SDL_GetError()));
    });
    addSeedButton(2, "貼上種子", Icon::Transfer, [this]() -> UiTask<> {
        std::unique_ptr<char, decltype(&SDL_free)> clipboard(SDL_GetClipboardText(), SDL_free);
        if (clipboard) co_await setSeed(clipboard.get(), "已從剪貼簿貼上戰鬥種子");
        else co_await showChessMessage(ui_, SDL_GetError());
    });
    addSeedButton(3, "重擲種子", Icon::Dice, [this] {
        const auto before = seed_;
        do seed_ = nextPvpBattleSeed(); while (seed_ == before);
        setStatus("已重擲戰鬥種子");
    });

    const auto doImport = [this]() -> UiTask<> {
        if (auto rival = co_await callbacks_.importOpponent()) setOpponent(std::move(*rival));
    };
    emptyImport_->onClick(doImport);

    addChild<Button>("匯出存檔", Layout::footerButton(0), Type::body, false, Icon::Save)->onClick([this]() -> UiTask<> {
        if (co_await callbacks_.exportSave()) setStatus("已匯出離線對戰檢查點");
    });
    importButton_ = addChild<Button>("匯入對手", Layout::footerButton(1), Type::body, false, Icon::Load);
    importButton_->onClick(doImport);
    startButton_ = addChild<Button>("開始對戰", Layout::footerButton(2), Type::sectionTitle, true, Icon::Play);
    startButton_->setEnabled(false).onClick(resultAction(true));
    backButton_ = addChild<Button>("返回", Layout::backButton, Type::body, false, Icon::Left);
    backButton_->onClick(backAction());
}

void ChessOfflineBattleScreen::setLocal(ChessPvpComposition local, std::string status)
{
    local_ = std::move(local);
    if (!status.empty()) setStatus(std::move(status));
    rebuildPreview();
    refreshPrefetch();
    refreshTeamControls();
}

void ChessOfflineBattleScreen::setOpponent(ChessPvpComposition opponent)
{
    opponent_ = std::move(opponent);
    selected_ = -1;
    drag_.reset();
    dragCancelled_ = false;
    teams_[1].firstSynergy = 0;
    setStatus("已載入並驗證對手存檔");
    rebuildPreview();
    refreshPrefetch();
    refreshTeamControls();
}

void ChessOfflineBattleScreen::resetSelection()
{
    selected_ = -1;
    drag_.reset();
    dragCancelled_ = false;
}

void ChessOfflineBattleScreen::setStatus(std::string message, bool negativeTone)
{
    status_ = std::move(message);
    statusNegative_ = negativeTone;
}

UiTask<> ChessOfflineBattleScreen::setSeed(std::string value, const char* message)
{
    boost::trim(value);
    std::uint32_t parsed{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (error != std::errc{} || end != value.data() + value.size())
    {
        co_await showChessMessage(ui_, std::format("戰鬥種子必須是 0 至 {} 的整數", std::numeric_limits<std::uint32_t>::max()));
        co_return;
    }
    seed_ = parsed;
    setStatus(message);
}

void ChessOfflineBattleScreen::rebuildPreview()
{
    analysis_.reset();
    localSynergies_.clear();
    previewError_.clear();
    const auto& content = session_.content();
    if (opponent_)
    {
        const auto request = offlinePvpRequest(local_, *opponent_, session_.state().options, seed_);
        std::string error;
        if (auto build = ChessStandaloneBattle::prepare(session_.sharedContent(), request, error))
        {
            analysis_ = analyzePreparedChessBattle(
                build->preparedBattle, content, session_.state().options.battleFrameLimit, EffectDescriptionStyle::Full);
            return;
        }
        previewError_ = std::move(error);
        setStatus(previewError_, true);
    }

    for (const auto& [definition, progress] : chessPreparationCombos(session_.state(), content))
    {
        if (!progress.active) continue;
        localSynergies_.push_back(chessComboMetadata(content, *definition, progress.physicalCount,
            progress.effectiveCount, progress.activeThresholdIndex, progress.nextThresholdIndex,
            progress.contributions, EffectDescriptionStyle::Full, progress.requiredCounts));
    }
}

void ChessOfflineBattleScreen::refreshPrefetch()
{
    if (!opponent_)
    {
        // Keep campaign fighter prefetch untouched until an opponent lineup needs icons.
        prefetch_.reset();
        return;
    }
    prefetch_.emplace();
    prefetch_->texture("chess-preparation");
    const auto& content = session_.content();
    for (int side = 0; side < 2; ++side)
    {
        const auto* team = teamComposition(side);
        if (!team) continue;
        for (const auto& piece : team->pieces)
        {
            if (const auto* role = content.role(piece.roleId); role && role->HeadID >= 0)
                prefetch_->texture("head", role->HeadID);
            if (piece.weaponItemId >= 0) prefetch_->texture("item", content.itemIconId(piece.weaponItemId));
            if (piece.armorItemId >= 0) prefetch_->texture("item", content.itemIconId(piece.armorItemId));
        }
        for (const int magicId : team->obtainedNeigongIds)
        {
            prefetch_->texture("chess-magic-icons", neigongDefinition(content, magicId).iconId);
        }
        for (const auto& combo : synergiesFor(side))
        {
            prefetch_->texture("chess-synergies", comboDefinition(content, combo.comboId).iconId);
        }
    }
}

void ChessOfflineBattleScreen::refreshTeamControls()
{
    const bool hasOpponent = opponent_.has_value();
    const bool ready = hasOpponent && previewError_.empty();
    emptyImport_->setVisible(!hasOpponent);
    importButton_->text = hasOpponent ? "替換對手" : "匯入對手";
    startButton_->setEnabled(ready);

    for (int i = 0; i < kChessFormationSlotCount; ++i)
    {
        const auto* piece = opponent_ ? pieceInSlot(*opponent_, i) : nullptr;
        opponentSlots_[i]->setVisible(piece != nullptr);
        opponentSlots_[i]->setEnabled(ready && piece != nullptr);
        opponentEquipment_[i][0]->setVisible(piece && piece->weaponItemId >= 0);
        opponentEquipment_[i][0]->setEnabled(ready && piece && piece->weaponItemId >= 0);
        opponentEquipment_[i][1]->setVisible(piece && piece->armorItemId >= 0);
        opponentEquipment_[i][1]->setEnabled(ready && piece && piece->armorItemId >= 0);
    }

    for (int side = 0; side < 2; ++side)
    {
        const auto* team = teamComposition(side);
        auto& controls = teams_[side];
        const int neigongCount = team ? static_cast<int>(team->obtainedNeigongIds.size()) : 0;
        controls.neigongButton->setVisible(neigongCount > 0);
        controls.neigongButton->text = std::format("內功 {}", neigongCount);

        const int comboCount = static_cast<int>(synergiesFor(side).size());
        if (controls.firstSynergy >= comboCount) controls.firstSynergy = 0;
        for (int i = 0; i < static_cast<int>(controls.synergyButtons.size()); ++i)
        {
            controls.synergyButtons[i]->setVisible(controls.firstSynergy + i < comboCount);
        }
        controls.synergyPager->setVisible(comboCount > Layout::synergiesPerPage);
    }
}

void ChessOfflineBattleScreen::layout()
{
    dragCancelled_ = false;
    backButton_->text = selected_ < 0 ? "返回" : "取消選取";
    localInspect_->setVisible(selected_ >= 0 && local_.formationSlots[selected_] >= 0);
}

const ChessPvpComposition* ChessOfflineBattleScreen::teamComposition(int side) const
{
    if (side == 0) return &local_;
    return opponent_ ? &*opponent_ : nullptr;
}

std::span<const ChessComboMetadata> ChessOfflineBattleScreen::synergiesFor(int side) const
{
    if (analysis_) return side == 0 ? analysis_->allySynergies : analysis_->enemySynergies;
    if (side == 0) return localSynergies_;
    return {};
}

const ChessPvpPiece* ChessOfflineBattleScreen::pieceInSlot(const ChessPvpComposition& team, int slot) const
{
    const int id = team.formationSlots[slot];
    if (id < 0) return nullptr;
    const auto found = std::ranges::find(team.pieces, id, &ChessPvpPiece::chessInstanceId);
    assert(found != team.pieces.end());
    return &*found;
}

const ChessPreparedBattleUnitAnalysis* ChessOfflineBattleScreen::analyzedUnit(int side, int chessInstanceId) const
{
    if (!analysis_) return nullptr;
    for (const auto& unit : analysis_->units)
    {
        if (unit.team == side && unit.chessInstanceId == chessInstanceId) return &unit;
    }
    return nullptr;
}

ChessComboBrowseData ChessOfflineBattleScreen::comboSource(int side) const
{
    if (analysis_)
    {
        return {
            .content = &session_.content(),
            .combos = synergiesFor(side),
            .units = analysis_->units,
            .team = side,
            .title = side == 0 ? "我方羈絆" : "對手羈絆",
        };
    }
    return {
        .content = &session_.content(),
        .state = &session_.state(),
        .title = "我方羈絆",
    };
}

Widget::PointerResult ChessOfflineBattleScreen::handleLocalSlotPointer(const PointerEvent& event, int slot)
{
    if (event.phase == PointerPhase::Cancel)
    {
        if (drag_ && drag_->dragging) dragCancelled_ = true;
        drag_.reset();
        return PointerResult::Ignored;
    }
    if (event.phase == PointerPhase::ButtonDown && event.button == SDL_BUTTON_LEFT)
    {
        if (local_.formationSlots[slot] >= 0)
            drag_ = FormationGesture{ slot, event.uiPosition };
        return PointerResult::Ignored;
    }
    if (!drag_ || drag_->source != slot
        || (event.phase != PointerPhase::Motion && event.phase != PointerPhase::ButtonUp))
        return PointerResult::Ignored;

    drag_->move(event.uiPosition);
    const bool dragging = drag_->dragging;
    if (dragging) selected_ = -1;
    const int target = event.insidePresent
        ? Layout::dropTargetSlot(home_, event.uiPosition, slot)
        : -1;
    drag_->dropTarget = target;
    if (event.phase == PointerPhase::ButtonUp)
    {
        drag_.reset();
        if (dragging)
        {
            if (target >= 0)
            {
                selected_ = -1;
                activate([this, slot, target] { return callbacks_.swap(slot, target); });
            }
            return PointerResult::Handled;
        }
        return PointerResult::Ignored;
    }
    return dragging ? PointerResult::Handled : PointerResult::Ignored;
}

UiTask<> ChessOfflineBattleScreen::inspectPiece(int side, int slot, std::optional<int> equipmentSlot)
{
    const auto* team = teamComposition(side);
    if (!team) co_return;
    const auto* piece = pieceInSlot(*team, slot);
    if (!piece) co_return;

    const auto& content = session_.content();
    if (const auto* unit = analyzedUnit(side, piece->chessInstanceId))
    {
        co_await showChessCharacterDialog(ui_,
            buildChessBattleCharacterPresentation(content, *unit, synergiesFor(side)),
            comboSource(side), equipmentSlot);
        co_return;
    }
    if (side == 0)
    {
        co_await showChessCharacterDialog(ui_,
            buildChessCharacterPresentation(content, session_.state(), piece->roleId, piece->star,
                piece->chessInstanceId, ChessCharacterContext::Owned),
            comboSource(0), equipmentSlot);
    }
}

UiTask<> ChessOfflineBattleScreen::showNeigong(int side)
{
    const auto* team = teamComposition(side);
    if (!team || team->obtainedNeigongIds.empty()) co_return;
    ChessSelection list{.title = side == 0 ? "我方內功" : "對手內功",
        .layout = ChessSelectionLayout::Neigong, .browseOnly = true};
    for (const auto& skill : session_.content().neigong())
    {
        if (team->obtainedNeigongIds.contains(skill.magicId))
            list.cards.push_back(chessNeigongCard(skill));
    }
    co_await runChessSelection(ui_, std::move(list));
}

void ChessOfflineBattleScreen::draw()
{
    UIRenderer::getInstance()->fillColor(canvasScrim, 0, 0, -1, -1);
    drawHeader();
    drawTeamPanel(0);
    drawTeamPanel(1);
    panel(Layout::vsBadge, { 25, 23, 22, 220 });
    UIRenderer::getInstance()->drawRoundedRect(line, Layout::vsBadge.x, Layout::vsBadge.y,
        Layout::vsBadge.w, Layout::vsBadge.h, Spacing::controlCorner);
    controlLabel(Layout::vsBadge, "VS", 20, gold);
    drawSeedBar();
    drawFooter();
}

void ChessOfflineBattleScreen::drawTopmostOverlay()
{
    if (!drag_ || !drag_->dragging) return;
    const auto* piece = pieceInSlot(local_, drag_->source);
    if (!piece) return;
    const auto* role = session_.content().role(piece->roleId);
    if (role && role->HeadID >= 0) drawFormationPortrait(drag_->point, role->HeadID);
}

void ChessOfflineBattleScreen::drawHeader() const
{
    page("離線對戰");
    drawRightText("困難模式 · 獨立對戰，不影響主線進度", Type::metadata, Layout::backButton.x - 16, 34, muted);
}

void ChessOfflineBattleScreen::drawTeamPanel(int side) const
{
    const bool rival = side == 1;
    const auto frame = Layout::teamPanel(side);
    const auto area = Layout::board(side);
    const auto* team = teamComposition(side);
    panel(frame);

    const std::string heading = rival ? "對手陣形" : "我方陣形";
    const int titleX = frame.x + 14;
    label(heading, Type::sectionTitle, titleX, frame.y + 14, rival ? negative : context);
    int cursorX = titleX + displayTextAdvance(heading, Type::sectionTitle) + 12;

    if (team)
    {
        const std::string count = std::format("{}名", team->pieces.size());
        label(count, Type::metadata, cursorX, frame.y + 18, ink);
        cursorX += displayTextAdvance(count, Type::metadata) + 10;

        const std::string talent = chessTalentName(team->talent);
        const int talentW = std::max(56, displayTextAdvance(talent, 14) + 16);
        drawPill({ cursorX, frame.y + 13, talentW, 24 }, talent, 14, activeFill, gold, line);
        cursorX += talentW + 8;

        if (rival)
        {
            drawPill({ cursorX, frame.y + 13, 60, 24 }, "已驗證", 14, { 42, 62, 42, 210 }, positive,
                Color{ positive.r, positive.g, positive.b, 90 });
        }
    }

    // Column labels aligned directly over the three formation columns.
    const std::array headers = rival
        ? std::array{ "← 前線", "中陣", "後方" }
        : std::array{ "後方", "中陣", "前線 →" };
    for (int col = 0; col < 3; ++col)
    {
        const int colX = area.x + Layout::boardPadding + col * (Layout::slotWidth + 12);
        controlLabel({ colX, frame.y + 48, Layout::slotWidth, 20 }, headers[col], Type::metadata, muted);
    }

    panel(area, quietFill);
    auto* renderer = UIRenderer::getInstance();
    if (!team)
    {
        drawEmptyOpponent();
    }
    else
    {
        for (int col = 1; col < 3; ++col)
        {
            const int dividerX = area.x + Layout::boardPadding + col * Layout::slotWidth + (col - 1) * 12 + 6;
            renderer->fillColor(line, dividerX, area.y + 8, 1, area.h - 16);
        }
        const auto& frames = rival ? away_ : home_;
        const bool dragging = !rival && drag_ && drag_->dragging;
        for (int i = 0; i < kChessFormationSlotCount; ++i)
        {
            const bool isDragSource = dragging && drag_->source == i;
            const bool isDragTarget = dragging && drag_->dropTarget == i;
            const bool isSelected = !rival && selected_ == i;
            const bool isSwapCandidate = !rival && ((dragging && !isDragSource) || (selected_ >= 0 && selected_ != i));
            auto state = rival ? opponentSlots_[i]->interaction() : localSlots_[i]->interaction();
            state.hovered = !dragging && state.hovered;
            state.selected = isSelected;
            state.action = team->formationSlots[i] >= 0;
            drawSlotCard(side, i, *team, frames[i], state, isDragSource, isDragTarget, isSwapCandidate);
        }
    }

    renderer->fillColor(line, frame.x + 14, frame.y + 404, frame.w - 28, 1);

    // Synergy row.
    const auto combos = synergiesFor(side);
    const auto& controls = teams_[side];
    if (!team)
    {
        label("匯入後顯示對手羈絆與內功", Type::metadata, frame.x + 16, frame.y + 419, muted);
    }
    else if (combos.empty())
    {
        label(rival && !previewError_.empty() ? "無法分析對手羈絆" : "尚未啟動羈絆",
            Type::metadata, frame.x + 16, frame.y + 419, muted);
    }
    else
    {
        for (int i = 0; i < static_cast<int>(controls.synergyButtons.size())
            && controls.firstSynergy + i < static_cast<int>(combos.size()); ++i)
        {
            const auto& combo = combos[controls.firstSynergy + i];
            const auto rect = controls.synergyButtons[i]->bounds();
            auto badgeState = controls.synergyButtons[i]->interaction();
            badgeState.hovered = !drag_ && badgeState.hovered;
            const bool active = badgeState.hovered || badgeState.focused;
            if (active) controlSurface(rect, badgeState);
            const auto& definition = comboDefinition(session_.content(), combo.comboId);
            asset("chess-synergies", definition.iconId, { rect.x + 2, rect.y + 3, 24, 24 });
            label(chessBattleComboCount(combo), 15, rect.x + 29, rect.y + 7, active ? gold : positive, 40);
        }
    }

    // Bottom status line inside the team panel.
    const int footerY = frame.y + 458;
    if (!rival)
    {
        if (drag_ && drag_->dragging)
        {
            const auto* source = pieceInSlot(local_, drag_->source);
            const auto sourceName = source ? session_.content().role(source->roleId)->Name : std::string{};
            if (drag_->dropTarget >= 0)
            {
                const auto* target = pieceInSlot(local_, drag_->dropTarget);
                const auto targetLabel = target
                    ? session_.content().role(target->roleId)->Name
                    : std::format("{:02} 空位", drag_->dropTarget + 1);
                label(std::format("放開交換：{} ↔ {}", sourceName, targetLabel), Type::metadata,
                    frame.x + 16, footerY, gold, frame.w - 32);
            }
            else
            {
                label(std::format("正在拖曳：{} · 移至目標格放開交換", sourceName), Type::metadata,
                    frame.x + 16, footerY, context, frame.w - 32);
            }
        }
        else if (selected_ >= 0)
        {
            const auto* piece = pieceInSlot(local_, selected_);
            const auto name = piece ? session_.content().role(piece->roleId)->Name : std::string{};
            label(std::format("已選 {:02} {} · 點選另一格交換", selected_ + 1, name), Type::metadata,
                frame.x + 16, footerY, gold, frame.w - 148);
        }
        else
        {
            label("拖曳或點選棋子交換陣位", Type::metadata, frame.x + 16, footerY, muted, frame.w - 32);
        }
    }
    else
    {
        const bool previewFailed = team && !previewError_.empty();
        label(previewFailed ? "對戰預覽準備失敗，無法檢視詳情"
                : team ? "點擊棋子或裝備檢視詳情"
                : "支援完整存檔與離線檢查點 JSON",
            Type::metadata, frame.x + 16, footerY, previewFailed ? negative : muted, frame.w - 32);
    }
}

void ChessOfflineBattleScreen::drawSlotCard(int side, int slot, const ChessPvpComposition& team, UiRect frame,
    const ControlState& state, bool dragSource, bool dragTarget, bool swapCandidate) const
{
    auto* renderer = UIRenderer::getInstance();
    const auto* piece = pieceInSlot(team, slot);
    if (!piece)
    {
        panel(frame, dragTarget ? activeFill : quietFill);
        if (dragTarget)
        {
            renderer->drawRoundedRect(gold, frame.x, frame.y, frame.w, frame.h, Spacing::controlCorner);
            renderer->drawRoundedRect(gold, frame.x + 1, frame.y + 1, frame.w - 2, frame.h - 2, Spacing::controlCorner);
        }
        else if (state.focused)
        {
            renderer->drawRoundedRect(focusLine, frame.x, frame.y, frame.w, frame.h, Spacing::controlCorner);
        }
        else
        {
            renderer->drawRoundedRect(swapCandidate ? Color{ context.r, context.g, context.b, 120 } : line,
                frame.x, frame.y, frame.w, frame.h, Spacing::controlCorner);
        }
        controlLabel(frame, std::format("{:02}  空位", slot + 1), Type::metadata,
            dragTarget ? gold : swapCandidate ? context : muted);
        return;
    }

    const bool rival = side == 1;
    const auto* role = session_.content().role(piece->roleId);
    assert(role);
    const int tier = piece->tier > 0 ? piece->tier : role->Cost;
    const Color tierColor = chessPieceTierColor(tier);

    controlSurface(frame, state);
    if (dragSource)
    {
        panel(frame, { 18, 17, 16, 175 });
        renderer->drawRoundedRect(context, frame.x, frame.y, frame.w, frame.h, Spacing::controlCorner);
    }
    else if (dragTarget)
    {
        panel(frame, activeFill);
        renderer->drawRoundedRect(gold, frame.x, frame.y, frame.w, frame.h, Spacing::controlCorner);
        renderer->drawRoundedRect(gold, frame.x + 1, frame.y + 1, frame.w - 2, frame.h - 2, Spacing::controlCorner);
    }
    else if (swapCandidate && state.hovered)
    {
        renderer->drawRoundedRect(gold, frame.x, frame.y, frame.w, frame.h, Spacing::controlCorner);
    }

    renderer->fillRoundedRect(tierColor, frame.x + 1, frame.y + 4, 3, frame.h - 8, 1);

    constexpr int portraitSize = 46;
    const UiRect portrait{ frame.x + 7, frame.y + (frame.h - portraitSize) / 2, portraitSize, portraitSize };
    asset("head", role->HeadID, portrait, true);

    const UiRect starStrip{ portrait.x, portrait.y + portrait.h - 14, portrait.w, 14 };
    panel(starStrip, { 25, 23, 22, 205 });
    const int starSize = std::min(12, 44 / std::max(1, piece->star));
    Font::getInstance()->draw(chessStars(piece->star), starSize,
        starStrip.x + (starStrip.w - piece->star * starSize) / 2, starStrip.y + 1, gold);

    const int textX = portrait.x + portrait.w + 7;
    const int nameMaxWidth = frame.w - (textX - frame.x) - 24;
    const int nameUnits = std::max(1, Font::getTextDrawSize(role->Name));
    const int nameSize = std::min(Type::body, std::max(13, nameMaxWidth * 2 / nameUnits));
    label(role->Name, nameSize, textX, frame.y + 9 + (Type::body - nameSize) / 2, tierColor, nameMaxWidth);

    drawRightText(std::format("{:02}", slot + 1), 13, frame.x + frame.w - 6, frame.y + 8, muted);
    label(std::format("{}費", tier), 14, textX, frame.y + 34, muted);

    for (int eq = 0; eq < 2; ++eq)
    {
        const int itemId = eq == 0 ? piece->weaponItemId : piece->armorItemId;
        if (itemId < 0) continue;
        const auto itemRect = Layout::slotEquipment(frame, eq);
        if (rival)
        {
            const auto eqState = opponentEquipment_[slot][eq]->interaction();
            if (eqState.hovered || eqState.focused) controlSurface(itemRect, eqState);
        }
        asset("item", session_.content().itemIconId(itemId), itemRect, true);
    }
}

void ChessOfflineBattleScreen::drawEmptyOpponent() const
{
    const auto area = Layout::board(1);
    asset("chess-preparation", iconId(Icon::Duel),
        { area.x + (area.w - 48) / 2, area.y + 52, 48, 48 }, false, muted);
    controlLabel({ area.x + 24, area.y + 114, area.w - 48, 32 }, "尚未匯入對手存檔", Type::sectionTitle, ink);
    controlLabel({ area.x + 24, area.y + 150, area.w - 48, 26 },
        "匯入困難模式存檔即可挑戰對方陣容", Type::metadata, muted);
    controlLabel({ area.x + 24, area.y + 174, area.w - 48, 26 },
        "不會替換你的主線進度", Type::metadata, muted);
}

void ChessOfflineBattleScreen::drawSeedBar() const
{
    const auto bar = Layout::seedBar;
    panel(bar);
    asset("chess-preparation", iconId(Icon::Dice), { bar.x + 18, bar.y + 17, 22, 22 }, false, gold);
    label("戰鬥種子", Type::metadata, bar.x + 48, bar.y + 20, muted);
    label(std::to_string(seed_), Type::sectionTitle, bar.x + 124, bar.y + 17, gold, 168);

    if (!status_.empty())
    {
        UIRenderer::getInstance()->fillColor(line, bar.x + 294, bar.y + 14, 1, bar.h - 28);
        label(status_, Type::metadata, bar.x + 310, bar.y + 20, statusNegative_ ? negative : positive, 380);
    }
}

void ChessOfflineBattleScreen::drawFooter() const
{
    const auto bar = Layout::footer;
    panel(bar);
    constexpr int hintX = 96;
    const int hintWidth = Layout::footerButton(0).x - hintX - 16;
    if (drag_ && drag_->dragging)
    {
        label("放開交換陣位", Type::body, hintX, bar.y + 21, gold, hintWidth);
    }
    else if (selected_ >= 0)
    {
        label("再選一格交換陣位", Type::body, hintX, bar.y + 21, gold, hintWidth);
    }
    else if (!opponent_)
    {
        label("匯入對手存檔後即可開始對戰", Type::body, hintX, bar.y + 21, muted, hintWidth);
    }
    else if (!previewError_.empty())
    {
        label(previewError_, Type::body, hintX, bar.y + 21, negative, hintWidth);
    }
    else
    {
        label("雙方就緒，隨時可開始對戰", Type::body, hintX, bar.y + 21, positive, hintWidth);
    }
}

} // namespace KysChess
