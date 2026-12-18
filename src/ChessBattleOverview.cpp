#include "ChessBattleOverview.h"
#include "ChessBattleMapDefinition.h"
#include "ChessNeigong.h"
#include "ChessRoleDefinition.h"
#include "ChessProgressionPlan.h"
#include "UIRenderer.h"
#include "UiFlow.h"

#include "Audio.h"
#include "ChessBattleOverviewLayout.h"
#include "ChessSelectionScreen.h"
#include "ChessVfxIds.h"
#include "BattleWugongVfx.h"
#include "BattleSceneRenderCommon.h"
#include "BattleSceneHades.h"
#include "ChessGameSession.h"
#include "ChessGuiBattleFlow.h"
#include "ChessPreparedBattleAnalysis.h"
#include "ChessPresentationHelpers.h"
#include "ChessPvp.h"
#include "ChessUiCommon.h"
#include "ChessUiStyle.h"
#include "GameUtil.h"
#include "BiomeKit.h"
#include "PaperSky.h"
#include "ScenePreloader.h"
#include "SystemSettings.h"
#include "UiRegion.h"
#include "UiScreen.h"

#include <algorithm>
#include <array>
#include <utility>
#include <format>
#include <map>
#include <set>
#include <stdexcept>
#include <vector>

namespace KysChess
{
namespace
{
using namespace ChessUiStyle;
namespace Layout = ChessBattleOverviewLayout;

using ScenePreloader::LoadQueue;
using Choice = BattleOverviewAction;

std::string fightTextureGroup(int headId)
{
    return std::format("fight/fight{:03}", headId);
}

void addFightIdleFrames(ScenePreloader::LoadQueue& queue, const std::string& group)
{
    queue.addTextureGroup("棋子待機動作", group, ScenePreloader::LoadPolicy::Required, {}, std::nullopt,
        [](TextureGroup* metadata) {
            const auto frames = BattleSceneRenderCommon::readBattleFightFramesForGroup(metadata);
            const auto poses = battleFightIdleFrameIndices(frames);
            return std::set<int>(poses.begin(), poses.end());
        });
}

constexpr std::array sharedEffects{VFX_DEFAULT_WUGONG, VFX_SHIELD_BLAST, VFX_BLADE_PROJECTILE, VFX_RESCUE_COUNTER};

std::set<std::string> battleEffects(const std::set<int>& effects)
{
    std::set<std::string> groups;
    groups.emplace(BattleCommonVfxGroup);
    for (const int id : effects) collectBattleVfxGroups(groups, id);
    return groups;
}

void addEffects(LoadQueue& queue, const std::set<std::string>& groups)
{
    for (const auto& path : groups) queue.addTextureGroup("武學特效", path);
}

void addAudioLoad(ScenePreloader::LoadQueue& queue, const std::string& title, BattleAudio kind, int id)
{
    if (id < 0) return;
    queue.add(title, [kind, id, title](LoadQueue& loads) -> UiTask<void> {
        auto* audio = Audio::getInstance();
        auto state = audio->preloadBattleAudio(kind, id);
        while (state == AssetReadiness::Loading)
        {
            co_await UiLoop::current().nextAnimationTick();
            state = audio->preloadBattleAudio(kind, id);
        }
        if (state == AssetReadiness::Failed) loads.fail(std::format("{} {}", title, id));
    });
}

void rightLabel(const std::string& text, int size, UiRect cell, Color color)
{
    Font::getInstance()->draw(text, size, cell.x + cell.w - 8 - displayTextAdvance(text, size), cell.y, color);
}

class BattleOverview : public UiScreen<Choice>
{
public:
    UiTask<void> waitForChoice(UiFlow ui);
    const ChessPreparedBattleAnalysis& analysis() const { return analysis_; }
    BattleOverview(const ChessGameSession& session, BattleAssetPreparation& preparation, BattleSceneHades& battle)
        : session_(session), battle_(battle), analysis_(analyzePreparedChessBattle(*session.state().preparedBattle,
              session.content(), session.state().options.battleFrameLimit, EffectDescriptionStyle::Full)),
          preparation_(preparation)
    {
        assert(analysis_.combatInitialized);
        setSize(1280, 720);
        for (const auto& unit : analysis_.units) teams_[unit.team].push_back(&unit);
        applyBattleOverviewSwaps(teams_[0], session.state().preparedBattle->formationSwaps, appliedSwaps_);
        for (const auto* ally : teams_[0]) slots_.push_back({ally->x, ally->y});
        for (const auto& team : teams_) assert(team.size() <= Layout::maximumUnits);
        rowCount_ = std::max(1, static_cast<int>(std::max(teams_[0].size(), teams_[1].size())));
        for (int side = 0; side < 2; ++side)
        {
            const auto& learned = session.state().preparedBattle->obtainedNeigongIdsByTeam[side];
            for (const auto& skill : session.content().neigong())
            {
                if (!learned.contains(skill.magicId)) continue;
                neigongs_[side].push_back(&skill);
                if (!neigongNames_[side].empty()) neigongNames_[side] += "、";
                neigongNames_[side] += skill.name;
            }
        }
        onClick([this]
            {
                const auto* focused = focusedChild();
                if (usesKeyboardFocus() && focused && !focused->enabled()) return;
                if (tapAnywhereEnabled()) request(Choice::Start);
            });
    }

private:
    bool positionSwapEnabled() const { return session_.state().options.positionSwapEnabled; }

    void drawAction(UiRegion& button, Choice choice, const char* caption, Icon icon)
    {
        auto state = button.interaction();
        state.primary = choice == Choice::Start;
        state.selected = requested_ == choice;
        controlButton(button.bounds(), caption, Type::sectionTitle, state, icon,
            state.primary ? darkLabel : ink, 22);
    }

    void draw() override
    {
        UIRenderer::getInstance()->fillColor(canvasScrim, 0, 0, 1280, 720);
        panel(16, 16, 1248, 52);
        label("戰前總覽", 24, 32, 29, gold, 180);
        label(analysis_.identity.chosenMapName, 18, 230, 33, muted, 500);
        label("開戰數值", Type::metadata, 1184, 34, context, 64);
        drawTeam(0);
        drawTeam(1);
        panel(16, 652, 1248, 60);
        // Reserve the bottom-left corner for web and mobile platform buttons.
        constexpr int statusX = 96;
        const int statusWidth = (positionSwapEnabled() ? Layout::mapFormation.x : Layout::proceed.x) - statusX - 20;
        if (preparation_.loading() && frames_++ >= ScenePreloader::LoadingGraceFrames)
        {
            const auto progress = preparation_.fraction();
            const auto hint = !requested_ ? "正在準備戰鬥" : *requested_ == Choice::Start ?
                "就緒後自動開戰" : "就緒後進入地圖預覽";
            label(std::format("{} · {}", hint, preparation_.activeLabel()), Type::body,
                statusX, 665, context, statusWidth - 72);
            rightLabel(std::format("{}%", static_cast<int>(progress * 100)), Type::body,
                {statusX + statusWidth - 68, 665, 76, 24}, ink);
            UIRenderer::getInstance()->fillColor(activeFill, statusX, 694, statusWidth, 4);
            UIRenderer::getInstance()->fillColor(context, statusX, 694, static_cast<int>(statusWidth * progress), 4);
        }
        else if (drag_ && drag_->active)
        {
            const auto occupant = [&](int row) {
                return std::format("{} ({}, {})", teams_[0][row]->name, slots_[row].x, slots_[row].y);
            };
            const auto target = drag_->target;
            const auto hint = target < 0 ? occupant(drag_->source) + " · 拖到另一枚我方棋子上交換陣位"
                : std::format("放開交換陣位 · {} 與 {}", occupant(drag_->source), occupant(target));
            label(hint, Type::body, statusX, 674, target < 0 ? context : gold, statusWidth);
        }
        else
        {
            std::string hint = canDrag() ? "拖曳我方棋子交換陣位 · 點選查看詳情" : "點選棋子、裝備、羈絆或內功查看詳情";
            if (tapAnywhereEnabled()) hint += " · 點擊空白處開戰";
            label(hint, Type::body, statusX, 674, muted, statusWidth);
        }
        if (positionSwapEnabled())
        {
            drawAction(*map_, Choice::Map, "地圖預覽", Icon::Map);
        }
        drawAction(*proceed_, Choice::Start, "開始戰鬥", Icon::Play);
        if (auto* focused = focusedChild(); focused && focused != proceed_ && focused != map_ && focused->hasKeyboardFocus())
        {
            const auto frame = focused->bounds();
            UIRenderer::getInstance()->drawRoundedRect(focusLine, frame.x, frame.y, frame.w, frame.h, Spacing::controlCorner);
        }
        if (drag_ && drag_->active)
        {
            const auto& drag = *drag_;
            const UiRect ghost{std::clamp(int(drag.point.x) - 22, 0, 1236),
                std::clamp(int(drag.point.y) - 22, 0, 676), 44, 44};
            panel(ghost.x, ghost.y, ghost.w, ghost.h, darkLabel);
            loadedAsset("head", teams_[0][drag.source]->headId, UiGeometry::inset(ghost, 2));
        }
    }

    void layout() override
    {
        if (proceed_)
        {
            if (appliedSwaps_ != session_.state().preparedBattle->formationSwaps.size()) syncFormation();
            return;
        }
        for (int side = 0; side < 2; ++side)
        {
            if (!neigongs_[side].empty())
            {
                neigongControls_[side] = &addControl(Layout::neigong(side), [this, side](UiFlow ui)
                    {
                        return showNeigong(ui, side);
                    });
            }
            for (int row = 0; row < teams_[side].size(); ++row)
            {
                const auto frame = Layout::row(side, row, rowCount_);
                const int dragSource = side == 0 && canDrag() ? row : -1;
                addControl(frame, [this, side, row](UiFlow ui) { return showUnit(ui, side, row); }, dragSource);
                const auto& unit = *teams_[side][row];
                for (int slot = 0; slot < 2; ++slot)
                {
                    if (side != 0 && (slot == 0 ? unit.weaponItemId : unit.armorItemId) < 0) continue;
                    auto& equipment = addControl(Layout::equipment(frame, slot), [this, side, row, slot](UiFlow ui)
                        {
                            return showUnit(ui, side, row, slot);
                        }, dragSource);
                    if (side == 0) allyEquipment_[row][slot] = &equipment;
                }
            }
            const auto& combos = synergies(side);
            for (int i = 0; i < Layout::synergiesPerPage && i < combos.size(); ++i)
            {
                auto& control = addControl(Layout::synergy(side, i, rowCount_), [this, side, i](UiFlow ui) -> UiTask<void>
                    {
                        const auto source = comboSource(side);
                        const int index = synergyPage_[side] * Layout::synergiesPerPage + i;
                        co_await showChessComboOverview(ui, source, source.combos[index].comboId);
                    });
                synergyControls_[side].push_back(&control);
            }
            if (combos.size() > Layout::synergiesPerPage)
            {
                pagers_[side] = &addControl(Layout::synergyPager(side, rowCount_),
                    [this, side, count = combos.size()]
                    {
                        synergyPage_[side] = (synergyPage_[side] + 1)
                            % ((count + Layout::synergiesPerPage - 1) / Layout::synergiesPerPage);
                        const int start = synergyPage_[side] * Layout::synergiesPerPage;
                        for (int i = 0; i < synergyControls_[side].size(); ++i)
                            synergyControls_[side][i]->setVisible(start + i < count);
                    });
            }
        }
        if (positionSwapEnabled())
        {
            map_ = &addControl(Layout::mapFormation, [this] { request(Choice::Map); });
        }
        proceed_ = &addControl(Layout::proceed, [this] { request(Choice::Start); });
        syncFormation();
        proceed_->focus();
    }

    bool onNavigate(UiNavigation navigation) override
    {
        return navigateFocus(navigation);
    }

    const ChessGameSession& session_;
    BattleSceneHades& battle_;
    ChessPreparedBattleAnalysis analysis_;
    BattleAssetPreparation& preparation_;
    void request(Choice choice)
    {
        requested_ = choice;
        changed_.notify();
    }
    UiSignal changed_;
    std::optional<Choice> requested_;
    int frames_{};
    UiRegion* map_{};
    struct Drag
    {
        int source;
        UiPoint start;
        UiPoint point;
        int target = -1;
        bool active{};
    };
    std::optional<Drag> drag_;
    std::size_t appliedSwaps_{};
    std::vector<Point> slots_;
    std::array<std::array<UiRegion*, 2>, Layout::maximumUnits> allyEquipment_{};

    bool canDrag() const { return positionSwapEnabled() && teams_[0].size() > 1; }

    class AllyRegion final : public UiRegion
    {
    public:
        AllyRegion(BattleOverview& screen, int row) : screen_(screen), row_(row) {}

        PointerResult onPointerEvent(const PointerEvent& event) override
        {
            return screen_.dragRow(event, row_);
        }

    private:
        BattleOverview& screen_;
        int row_;
    };

    PointerResult dragRow(const PointerEvent& event, int row)
    {
        if (event.phase == PointerPhase::Cancel) drag_.reset();
        if (event.phase == PointerPhase::ButtonDown && event.button == SDL_BUTTON_LEFT)
            drag_ = Drag{row, event.uiPosition, event.uiPosition};
        if (!drag_ || (event.phase != PointerPhase::Motion && event.phase != PointerPhase::ButtonUp))
            return PointerResult::Ignored;

        auto& drag = *drag_;
        drag.point = event.uiPosition;
        const float dx = drag.point.x - drag.start.x;
        const float dy = drag.point.y - drag.start.y;
        drag.active |= dx * dx + dy * dy >= 8 * 8;
        drag.target = event.insidePresent ? Layout::swapTarget(drag.point, row, static_cast<int>(teams_[0].size()), rowCount_) : -1;
        const bool active = drag.active;
        if (event.phase == PointerPhase::ButtonUp)
        {
            const int target = drag.target;
            drag_.reset();
            if (active && target >= 0)
            {
                battle_.swapFormationPositions(teams_[0][row]->unitId, teams_[0][target]->unitId);
                syncFormation();
            }
        }
        return active ? PointerResult::Handled : PointerResult::Ignored;
    }

    void syncFormation()
    {
        auto& allies = teams_[0];
        applyBattleOverviewSwaps(allies, session_.state().preparedBattle->formationSwaps, appliedSwaps_);
        for (int i = 0; i < allies.size(); ++i)
        {
            allyEquipment_[i][0]->setVisible(allies[i]->weaponItemId >= 0);
            allyEquipment_[i][1]->setVisible(allies[i]->armorItemId >= 0);
        }
    }
    std::array<std::vector<const ChessPreparedBattleUnitAnalysis*>, 2> teams_;
    int rowCount_{};
    std::array<std::vector<const NeigongDef*>, 2> neigongs_;
    std::array<std::string, 2> neigongNames_;
    std::array<UiRegion*, 2> neigongControls_{};
    std::array<int, 2> synergyPage_{};
    std::array<std::vector<UiRegion*>, 2> synergyControls_;
    std::array<UiRegion*, 2> pagers_{};
    UiRegion* proceed_{};

    UiRegion& addControl(UiRect frame, UiAction action, int dragSource = -1)
    {
        UiRegion& region = dragSource < 0 ? *addChild<UiRegion>() : *addChild<AllyRegion>(*this, dragSource);
        region.setFrame(frame);
        region.onClick(std::move(action));
        return region;
    }

    bool tapAnywhereEnabled() const { return SystemSettings::getInstance()->data().preBattleTapAnywhere; }

    const std::vector<ChessComboMetadata>& synergies(int side) const
    {
        return side == 0 ? analysis_.allySynergies : analysis_.enemySynergies;
    }

    const ComboDef& comboDefinition(int id) const
    {
        const auto& definitions = session_.content().combos();
        const auto definition = std::ranges::find(definitions, id, &ComboDef::id);
        assert(definition != definitions.end());
        return *definition;
    }

    void drawTeam(int side)
    {
        const auto frame = Layout::team(side);
        const int x = frame.x + 12;
        panel(frame.x, frame.y, frame.w, frame.h);
        label(std::format("{}　{}名", side == 0 ? "我方" : "敵方", teams_[side].size()),
            Type::sectionTitle, x, frame.y + 14, side == 0 ? positive : negative, 140);
        if (const auto* button = neigongControls_[side])
        {
            const auto area = button->bounds();
            controlSurface(area, button->interaction());
            asset("chess-preparation", iconId(Icon::Book), { area.x + 8, area.y + 6, 22, 22 }, false, gold);
            label("內功", Type::metadata, area.x + 36, area.y + 9, gold, 36);
            label(neigongNames_[side], Type::metadata, area.x + 80, area.y + 9, ink, area.w - 112);
            asset("chess-preparation", iconId(Icon::Right), { area.x + area.w - 24, area.y + 9, 16, 16 }, false, muted);
        }
        const std::array headers{ "棋子", "星", "生命", "攻擊", "防禦", "輕功", "裝備" };
        for (int column = 0; column < headers.size(); ++column)
        {
            const int tableColumn = column == headers.size() - 1 ? Layout::equipmentColumn : column + 1;
            const auto cell = Layout::columns.cell({ x, Layout::rowsTop - 24, 592, 20 }, tableColumn);
            if (tableColumn >= Layout::statColumnStart && tableColumn < Layout::statColumnEnd)
                rightLabel(headers[column], Type::metadata, cell, muted);
            else
                label(headers[column], Type::metadata, cell.x, cell.y, muted, cell.w);
        }
        auto& pointer = PointerInput::instance();
        const auto hovered = [&](UiRect area)
        {
            return !(drag_ && drag_->active) && isInputOwner() && !usesKeyboardFocus() && pointer.hasMouseHover()
                && area.contains(pointer.logicalPointerUiPosition());
        };
        for (int i = 0; i < static_cast<int>(teams_[side].size()); ++i)
        {
            const auto& unit = *teams_[side][i];
            const auto& stats = *unit.initializedCombatStats;
            const auto row = Layout::row(side, i, rowCount_);
            if (side == 0 && drag_ && drag_->active && (i == drag_->source || i == drag_->target))
            {
                panel(row.x, row.y, row.w, row.h, activeFill);
                UIRenderer::getInstance()->drawRoundedRect(i == drag_->target ? gold : context,
                    row.x, row.y, row.w, row.h, Spacing::controlCorner);
            }
            else if (hovered(row)) panel(row.x, row.y, row.w, row.h, activeFill);
            else if (i % 2 == 0) panel(row.x, row.y, row.w, row.h, quietFill);
            const int portrait = std::min(42, row.h - 4);
            loadedAsset("head", unit.headId, { x, row.y + (row.h - portrait) / 2, portrait, portrait });
            const int textY = row.y + (row.h - Type::body) / 2;
            const auto name = Layout::columns.cell(row, 1);
            const auto star = Layout::columns.cell(row, 2);
            label(unit.name, Type::body, name.x, textY, chessPieceTierColor(unit.tier), name.w - 6);
            label(std::format("★{}", unit.star), Type::body, star.x, textY, gold, star.w - 4);
            const std::array values{ stats.maxHp, stats.attack, stats.defence, stats.speed };
            const std::array colors{ positive, ink, ink, context };
            for (int column = 0; column < values.size(); ++column)
            {
                auto cell = Layout::columns.cell(row, column + Layout::statColumnStart);
                cell.y = textY;
                rightLabel(std::to_string(values[column]), Type::body, cell, colors[column]);
            }
            for (int slot = 0; slot < 2; ++slot)
            {
                const int item = slot == 0 ? unit.weaponItemId : unit.armorItemId;
                if (item < 0) continue;
                const auto rect = Layout::equipment(row, slot);
                if (hovered(rect)) controlSurface(rect, { .hovered = true });
                if (!loadedAsset("item", item, rect))
                    asset("chess-preparation", iconId(slot == 0 ? Icon::Sword : Icon::Armor), rect, false, muted);
            }
        }
        const auto& combos = synergies(side);
        const int start = synergyPage_[side] * Layout::synergiesPerPage;
        for (int i = 0; i < Layout::synergiesPerPage && start + i < static_cast<int>(combos.size()); ++i)
        {
            const auto& combo = combos[start + i];
            const auto rect = Layout::synergy(side, i, rowCount_);
            const bool synHovered = hovered(rect);
            if (synHovered) controlSurface(rect, { .hovered = true });
            loadedAsset("chess-synergies", comboDefinition(combo.comboId).iconId, {rect.x + 2, rect.y + 3, 24, 24});
            const int threshold = combo.nextThresholdIndex >= 0 ? combo.nextThresholdIndex : static_cast<int>(combo.thresholds.size()) - 1;
            label(std::format("{}/{}", combo.effectiveCount, combo.thresholds[threshold].requiredCount), 15,
                rect.x + 28, rect.y + 7, synHovered ? gold : positive, 40);
        }
        if (const auto* pager = pagers_[side])
            controlButton(pager->bounds(), {}, Type::body, pager->interaction(), Icon::Right, ink, 18);
    }

    ChessComboBrowseData comboSource(int side) const
    {
        return {
            .content = &session_.content(),
            .combos = synergies(side),
            .units = analysis_.units,
            .team = side,
            .title = side == 0 ? "我方羈絆" : "敵方羈絆",
        };
    }

    UiTask<void> showUnit(UiFlow ui, int side, int row, std::optional<int> equipmentSlot = std::nullopt)
    {
        std::vector<ChessSelectionItem> items(1);
        items.front().character = buildChessBattleCharacterPresentation(session_.content(), *teams_[side][row], synergies(side));
        items.front().comboSource = [this, side] { return comboSource(side); };
        ChessSelectionScreen dialog("角色詳情", std::move(items));
        dialog.setCharacterDialog(usesKeyboardFocus(), equipmentSlot);
        co_await ui.run(dialog);
    }

    UiTask<void> showNeigong(UiFlow ui, int side)
    {
        std::vector<ChessSelectionItem> items;
        for (const auto* skill : neigongs_[side]) items.push_back(chessNeigongCard(*skill, true));
        ChessSelectionScreen list(side == 0 ? "我方內功" : "敵方內功", std::move(items));
        list.setBrowseOnly(true);
        co_await ui.run(list);
    }
};

UiTask<void> BattleOverview::waitForChoice(UiFlow ui)
{
    for (;;)
    {
        if (!requested_) co_await changed_.wait();
        if (!preparation_.ready(*requested_))
        {
            // The player may choose to edit while a previously requested start is pending.
            co_await boost::cobalt::left_race(changed_.wait(), preparation_.waitFor(*requested_));
            if (!preparation_.ready(*requested_))
            {
                if (!preparation_.loading()) co_return; // The failure screen takes over.
                continue;
            }
        }
        if (ui.ownsInput(*this) && !actionRunning() && !drag_)
        {
            co_await complete(*std::exchange(requested_, std::nullopt));
            co_return;
        }
        co_await ui.nextAnimationTick();
    }
}

}

BattleAssetPreparation::BattleAssetPreparation(const ChessGameSession& session, bool autoStart) : autoStart_(autoStart)
{
    prefetch_.emplace();
    prefetch_->texture("chess-preparation");
    const auto& roster = session.state().preparedBattle->units;
    for (const auto& unit : roster)
    {
        const auto& role = *session.content().role(unit.roleId);
        if (role.HeadID >= 0) fighters_.insert(fightTextureGroup(role.HeadID));
        if (role.HeadID >= 0) prefetch_->texture("head", role.HeadID);
        if (unit.weaponItemId >= 0) prefetch_->texture("item", unit.weaponItemId);
        if (unit.armorItemId >= 0) prefetch_->texture("item", unit.armorItemId);
    }
    for (const auto& learned : session.state().preparedBattle->obtainedNeigongIdsByTeam)
        for (const auto& skill : session.content().neigong())
            if (learned.contains(skill.magicId)) prefetch_->texture("item", skill.itemId);
    for (const auto& path : fighters_) prefetch_->texture(path);
}

UiTask<void> BattleAssetPreparation::warmSharedAssets(UiFlow& ui)
{
    co_await ui.nextDisplayFrame();
    LoadQueue warm(LoadQueue::Priority::Background);
    BattleSceneRenderCommon::queueFloatingTextGlyphs(warm, {});
    addEffects(warm, battleEffects({sharedEffects.begin(), sharedEffects.end()}));
    warm.flushAtlas();
    co_await warm.run();
}

UiTask<void> BattleAssetPreparation::duringMapSelection(UiFlow& ui, UiTask<void> choose)
{
    LoadQueue warm(LoadQueue::Priority::Background);
    auto select = [&]() -> UiTask<void> {
        co_await std::move(choose);
        warm.drain();
    };
    auto load = [&]() -> UiTask<void> {
        co_await ui.nextDisplayFrame();
        for (const auto& group : fighters_) addFightIdleFrames(warm, group);
        warm.flushAtlas();
        for (const auto& group : fighters_) warm.addTextureGroup("棋子動作", group);
        addEffects(warm, battleEffects({sharedEffects.begin(), sharedEffects.end()}));
        warm.flushAtlas();
        co_await warm.run();
    };
    co_await boost::cobalt::join(select(), load());
}

void BattleAssetPreparation::prepare(const ChessGameSession& session, const ChessPreparedBattleAnalysis& analysis,
    BattleSceneHades& battle)
{
    assert(loads_.end() == 0);
    // Reorder any queued hints after map selection. In-flight and completed
    // requests are shared by the two scopes.
    prefetch_.emplace();
    prefetch_->confirm();

    std::set<std::pair<std::string, int>> portraits;
    std::set<int> fighterHeads;
    for (const auto& unit : analysis.units)
    {
        portraits.emplace("head", unit.headId);
        if (unit.weaponItemId >= 0) portraits.emplace("item", unit.weaponItemId);
        if (unit.armorItemId >= 0) portraits.emplace("item", unit.armorItemId);
        fighterHeads.insert(unit.headId);
    }
    const auto comboIconId = [&](int id) {
        const auto& definitions = session.content().combos();
        const auto definition = std::ranges::find(definitions, id, &ComboDef::id);
        assert(definition != definitions.end());
        return definition->iconId;
    };
    for (int side = 0; side < 2; ++side)
    {
        const auto& learned = session.state().preparedBattle->obtainedNeigongIdsByTeam[side];
        for (const auto& skill : session.content().neigong())
            if (learned.contains(skill.magicId)) portraits.emplace("item", skill.itemId);
        for (const auto& combo : (side == 0 ? analysis.allySynergies : analysis.enemySynergies))
            portraits.emplace("chess-synergies", comboIconId(combo.comboId));
    }

    const auto map = session.content().battleMaps().find(analysis.identity.chosenMapId);
    assert(map != session.content().battleMaps().end());
    const int battlefield = session.state().preparedBattle->layout == PreparedChessBattleLayout::PvpArena
        ? ChessPvpMapLayout::BattlefieldId : map->second.battlefieldId;
    const auto terrain = session.content().battlefields().find(battlefield);
    assert(terrain != session.content().battlefields().end());
    const bool fullMapEarthSupported = KysChess::supportsFullMapEarthCanvas(
        Engine::getInstance()->getMaxTextureSize(), GameUtil::isLegacyBrowser());
    const auto visualTheme = KysChess::chessBattleThemeForSession(session.state(), session.content());
    const auto kit = KysChess::resolveBattlefieldBiomeKit(terrain->second, visualTheme.biomeTheme).value();
    // Classic lighting scatters through these props, including after a mid-battle view switch.
    std::map<BiomeKitPack, std::set<int>> whiteMasks;
    for (const auto& cell : kit.cells)
        for (const auto ref : {cell.foregroundPrimary, cell.foregroundSecondary})
            if (ref.valid()) whiteMasks[ref.pack].insert(ref.spriteId);
    // Upload only the biome sprites referenced by this battlefield so shared biome atlas pages stay unsplit.
    auto referencedSprites = kit.collectReferencedSprites();

    // Prefetch formation-critical assets first: selected terrain, UI/portraits, and fighter archives.
    for (const auto pack : kit.requiredPacks)
        prefetch_->texture(std::string(biomeKitTextureGroup(pack)));
    prefetch_->texture("chess-preparation");
    for (const auto& [group, id] : portraits) prefetch_->texture(group, id);
    for (const int head : fighterHeads) prefetch_->texture(fightTextureGroup(head));

    const bool loadPaperSky = fullMapEarthSupported && SystemSettings::getInstance()->data().paperBattleView;
    if (loadPaperSky) prefetch_->texture(PaperSky::PanoramaGroup, 0);

    // UI, portraits, selected terrain, and all four idle facings per fighter.
    for (const auto& [group, id] : portraits)
        loads_.addTexture("棋子與裝備圖示", group, id, ScenePreloader::LoadPolicy::AllowMissing);
    loads_.addTextureGroup("介面圖示", "chess-preparation", ScenePreloader::LoadPolicy::Optional);
    for (const auto pack : kit.requiredPacks)
    {
        const std::string group(biomeKitTextureGroup(pack));
        const auto it = referencedSprites.find(pack);
        loads_.addTextureGroup("場景模組", group, ScenePreloader::LoadPolicy::Required,
            std::move(whiteMasks[pack]), it != referencedSprites.end() ? std::move(it->second) : std::set<int>{});
    }
    if (loadPaperSky && !session.state().options.positionSwapEnabled)
        loads_.addTexture("戰場天空", PaperSky::PanoramaGroup, 0, ScenePreloader::LoadPolicy::Optional);
    loads_.flushAtlas();
    loads_.add("戰場地形", [&battle](LoadQueue&) -> UiTask<void> {
        battle.beginPreview();
        co_return;
    });
    // Publish a few fighters at a time. A renderer must never force a pending
    // atlas page to upload or synchronously open the next fighter archive.
    constexpr int batchSize = 4;
    for (auto first = fighterHeads.begin(); first != fighterHeads.end();)
    {
        const auto last = std::ranges::next(first, batchSize, fighterHeads.end());
        for (auto it = first; it != last; ++it) addFightIdleFrames(loads_, fightTextureGroup(*it));
        loads_.flushAtlas();
        loads_.add("棋子入場", [&battle, heads = std::vector<int>(first, last)](LoadQueue&) -> UiTask<void> {
            battle.revealFighters(heads);
            co_return;
        });
        first = last;
    }
    formation_ = loads_.end();

    // Prefetch combat-only assets after formation assets so the bounded browser queue stays aligned.
    std::set<int> effects(sharedEffects.begin(), sharedEffects.end());
    effects.insert(analysis.presentationAssets.visualEffectIds.begin(), analysis.presentationAssets.visualEffectIds.end());
    const auto vfxGroups = battleEffects(effects);
    for (const auto& path : vfxGroups) prefetch_->texture(path);
    prefetch_->texture("cloud");
    battleMusicId_ = session.state().preparedBattle->kind == PreparedChessBattleKind::Standalone
        ? map->second.musicId
        : getRandomBattleMusic();
    Audio::getInstance()->prefetchMusic(battleMusicId_);
    for (const int id : analysis.presentationAssets.attackSoundIds)
        if (id >= 0) prefetch_->file(Audio::battleSoundPath(BattleAudio::Attack, id));
    for (const int id : analysis.presentationAssets.impactSoundIds)
        if (id >= 0) prefetch_->file(Audio::battleSoundPath(BattleAudio::Effect, id));

    // remaining fighter frames, VFX + metadata, sky/cloud, glyphs, and sounds.
    for (const int head : fighterHeads)
        loads_.addTextureGroup("棋子動作", fightTextureGroup(head));
    addEffects(loads_, vfxGroups);
    loads_.add("通用特效資料", [](LoadQueue&) -> UiTask<void> {
        battleCommonVfxClip(BattleCommonVfx::Block);
        co_return;
    });
    for (int id : effects)
    {
        if (id < 0) continue;
        loads_.add("武學特效資料", [id](LoadQueue&) -> UiTask<void> {
            battleWugongVfxProfile(id);
            co_return;
        });
    }
    loads_.addTextureGroup("戰場雲層", "cloud", ScenePreloader::LoadPolicy::Optional);
    if (loadPaperSky && session.state().options.positionSwapEnabled)
        loads_.addTexture("戰場天空", PaperSky::PanoramaGroup, 0, ScenePreloader::LoadPolicy::Optional);
    std::string skillNames;
    for (const auto& unit : analysis.units) skillNames += unit.skillNames;
    BattleSceneRenderCommon::queueFloatingTextGlyphs(loads_, skillNames);
    for (const int id : analysis.presentationAssets.attackSoundIds)
        addAudioLoad(loads_, "攻擊音效", BattleAudio::Attack, id);
    for (const int id : analysis.presentationAssets.impactSoundIds)
        addAudioLoad(loads_, "武學音效", BattleAudio::Effect, id);
    loads_.flushAtlas();
}

UiTask<void> BattleAssetPreparation::run(UiFlow& ui, const ChessGameSession& session, BattleSceneHades& battle)
{
    BattleOverview view(session, *this, battle);
    prepare(session, view.analysis(), battle);
    UiSignal failure;
    auto load = [&]() -> UiTask<void> {
        co_await ui.nextDisplayFrame();
        co_await loads_.run();
        if (!loads_.failedAsset().empty()) failure.notify();
    };
    auto choose = [&]() -> UiTask<void> {
        for (;;)
        {
            const auto choice = co_await ui.run(view, view.waitForChoice(ui));
            if (choice == Choice::Start) co_return;
            co_await battle.editFormation(ui);
        }
    };
    if (autoStart_)
    {
        co_await load();
        if (!loads_.failedAsset().empty()) throw std::runtime_error(loads_.failedAsset());
    }
    else
    {
        co_await boost::cobalt::join(load(), boost::cobalt::left_race(failure.wait(), choose()));
    }
    if (!loads_.failedAsset().empty()) co_await ScenePreloader::showLoadFailure(ui, loads_.failedAsset());
    prefetch_.reset();
}
}
