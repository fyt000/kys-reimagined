#include "ChessBattleOverview.h"
#include "ChessBattleMapDefinition.h"
#include "ChessNeigong.h"
#include "ChessRoleDefinition.h"
#include "ChessProgressionPlan.h"
#include "UIRenderer.h"
#include "UiFlow.h"

#include "Audio.h"
#include "ChessBattleOverviewLayout.h"
#include "ChessCharacterUi.h"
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
#include "Button.h"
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

std::string fightTextureGroup(int fighterId)
{
    return std::format("fight/fight{:03}", fighterId);
}

void addFightIdleFrames(LoadQueue& queue, const std::string& group, std::function<void()> onUploaded = {})
{
    queue.addTextureGroup("棋子待機動作", group, ScenePreloader::LoadPolicy::Required, {}, std::nullopt,
        [](TextureGroup* metadata) {
            const auto poses = battleFightIdleFrameIndices(BattleSceneRenderCommon::readBattleFightLayout(metadata));
            return std::set<int>(poses.begin(), poses.end());
        }, std::move(onUploaded));
}

constexpr std::array sharedEffects{VFX_DEFAULT_WUGONG, VFX_SHIELD_BLAST, VFX_BLADE_PROJECTILE};

std::set<std::string> battleEffects(const std::set<int>& effects)
{
    std::set<std::string> groups;
    groups.emplace(BattleCommonVfxGroup);
    groups.emplace(BattleSynergyVfxGroup);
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
    const ChessPreparedBattleAnalysis& analysis() const { return analysis_; }
    BattleOverview(const ChessGameSession& session, BattleAssetPreparation& preparation, BattleSceneHades& battle)
        : session_(session), battle_(battle), analysis_(analyzePreparedChessBattle(*session.state().preparedBattle,
              session.content(), session.state().options.battleFrameLimit, EffectDescriptionStyle::Full)),
          preparation_(preparation)
    {
        assert(analysis_.combatInitialized);
        setFrame({0, 0, 1280, 720});
        setFocusNavigation(UiFocusDirection::Spatial);
        for (const auto& unit : analysis_.units) teams_[unit.team].units.push_back(&unit);
        applyBattleOverviewSwaps(teams_[0].units, session.state().preparedBattle->formationSwaps, appliedSwaps_);
        for (const auto* ally : teams_[0].units) slots_.push_back({ally->x, ally->y});
        for (const auto& team : teams_) assert(team.units.size() <= Layout::maximumUnits);
        rowCount_ = std::max(1, static_cast<int>(std::max(teams_[0].units.size(), teams_[1].units.size())));
        for (int side = 0; side < 2; ++side)
        {
            const auto& learned = session.state().preparedBattle->obtainedNeigongIdsByTeam[side];
            for (const auto& skill : session.content().neigong())
            {
                if (!learned.contains(skill.magicId)) continue;
                teams_[side].skills.push_back(&skill);
                if (!teams_[side].skillNames.empty()) teams_[side].skillNames += "、";
                teams_[side].skillNames += skill.name;
            }
        }
        buildControls();
        onOpen([this] { syncFormation(); });
        onClick([this]
            {
                const auto* focused = focusedChild();
                if (usesKeyboardFocus() && focused && !focused->enabled()) return;
                if (tapAnywhereEnabled()) request(Choice::Start);
            });
    }

private:
    bool positionSwapEnabled() const { return session_.state().options.positionSwapEnabled; }

    void request(Choice choice)
    {
        // A pending Start can still be replaced with Map while combat assets load.
        requested_ = choice;
        if (preparation_.ready(choice)) complete(*std::exchange(requested_, std::nullopt));
    }

    void layout() override
    {
        if (requested_ && isInputOwner() && !actionRunning() && !drag_) request(*requested_);
        if (map_) map_->selected = requested_ == Choice::Map;
        proceed_->selected = requested_ == Choice::Start;
    }

    void draw() override
    {
        UIRenderer::getInstance()->fillColor(canvasScrim, 0, 0, -1, -1);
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
        else if (drag_ && drag_->dragging)
        {
            const auto occupant = [&](int row) {
                return std::format("{} ({}, {})", teams_[0].units[row]->name, slots_[row].x, slots_[row].y);
            };
            const auto target = drag_->dropTarget;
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
        if (auto* focused = focusedChild(); focused && focused != proceed_ && focused != map_ && focused->hasKeyboardFocus())
        {
            const auto frame = focused->bounds();
            UIRenderer::getInstance()->drawRoundedRect(focusLine, frame.x, frame.y, frame.w, frame.h, Spacing::controlCorner);
        }
        if (drag_ && drag_->dragging) drawFormationPortrait(drag_->point, teams_[0].units[drag_->source]->headId);
    }

    void buildControls()
    {
        for (int side = 0; side < 2; ++side)
        {
            if (!teams_[side].skills.empty())
            {
                teams_[side].skillButton = &addControl(Layout::neigong(side), [this, side](UiFlow ui)
                    {
                        return showNeigong(ui, side);
                    });
            }
            for (int row = 0; row < teams_[side].units.size(); ++row)
            {
                const auto frame = Layout::row(side, row, rowCount_);
                const int dragSource = side == 0 && canDrag() ? row : -1;
                addControl(frame, [this, side, row](UiFlow ui) { return showUnit(ui, side, row); }, dragSource);
                const auto& unit = *teams_[side].units[row];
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
            auto& team = teams_[side];
            const auto& combos = synergies(side);
            for (int i = 0; i < Layout::synergiesPerPage && i < combos.size(); ++i)
            {
                team.badges.push_back(&addControl(Layout::synergy(side, i, rowCount_), [this, side, i](UiFlow ui) {
                    const auto source = comboSource(side);
                    return showChessComboOverview(ui, source, source.combos[teams_[side].firstBadge + i].comboId);
                }));
            }
            if (combos.size() > Layout::synergiesPerPage)
            {
                auto* pager = addChild<Button>("", Layout::synergyPager(side, rowCount_), Type::body, false, Icon::Right);
                pager->onClick([&team, count = combos.size()] {
                    team.firstBadge += Layout::synergiesPerPage;
                    if (team.firstBadge >= count) team.firstBadge = 0;
                    for (int i = 0; i < team.badges.size(); ++i)
                        team.badges[i]->setVisible(team.firstBadge + i < count);
                });
            }
        }
        if (positionSwapEnabled())
        {
            map_ = addChild<Button>("地圖預覽", Layout::mapFormation, Type::sectionTitle, false, Icon::Map);
            map_->onClick([this] { request(Choice::Map); });
        }
        proceed_ = addChild<Button>("開始戰鬥", Layout::proceed, Type::sectionTitle, true, Icon::Play);
        proceed_->onClick([this] { request(Choice::Start); });
        proceed_->focus();
    }

    const ChessGameSession& session_;
    BattleSceneHades& battle_;
    ChessPreparedBattleAnalysis analysis_;
    BattleAssetPreparation& preparation_;
    std::optional<Choice> requested_;
    int frames_{};
    Button *map_{}, *proceed_{};
    std::optional<FormationGesture> drag_;
    std::size_t appliedSwaps_{};
    std::vector<Point> slots_;
    std::array<std::array<UiRegion*, 2>, Layout::maximumUnits> allyEquipment_{};

    bool canDrag() const { return positionSwapEnabled() && teams_[0].units.size() > 1; }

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
            drag_ = FormationGesture{row, event.uiPosition};
        if (!drag_ || (event.phase != PointerPhase::Motion && event.phase != PointerPhase::ButtonUp))
            return PointerResult::Ignored;

        drag_->move(event.uiPosition);
        const bool dragging = drag_->dragging;
        const int target = event.insidePresent ? Layout::swapTarget(event.uiPosition, row, int(teams_[0].units.size()), rowCount_) : -1;
        drag_->dropTarget = target;
        if (event.phase == PointerPhase::ButtonUp)
        {
            drag_.reset();
            if (dragging && target >= 0)
            {
                battle_.swapFormationPositions(teams_[0].units[row]->unitId, teams_[0].units[target]->unitId);
                syncFormation();
            }
        }
        return dragging ? PointerResult::Handled : PointerResult::Ignored;
    }

    void syncFormation()
    {
        auto& allies = teams_[0].units;
        applyBattleOverviewSwaps(allies, session_.state().preparedBattle->formationSwaps, appliedSwaps_);
        for (int i = 0; i < allies.size(); ++i)
        {
            allyEquipment_[i][0]->setVisible(allies[i]->weaponItemId >= 0);
            allyEquipment_[i][1]->setVisible(allies[i]->armorItemId >= 0);
        }
    }
    struct Team
    {
        std::vector<const ChessPreparedBattleUnitAnalysis*> units;
        std::vector<const NeigongDef*> skills;
        std::string skillNames;
        UiRegion* skillButton{};
        std::vector<UiRegion*> badges;
        int firstBadge{};
    };
    std::array<Team, 2> teams_;
    int rowCount_{};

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

    void drawTeam(int side)
    {
        const auto frame = Layout::team(side);
        const int x = frame.x + 12;
        panel(frame.x, frame.y, frame.w, frame.h);
        label(std::format("{}　{}名", side == 0 ? "我方" : "敵方", teams_[side].units.size()),
            Type::sectionTitle, x, frame.y + 14, side == 0 ? positive : negative, 140);
        if (const auto* button = teams_[side].skillButton)
        {
            const auto area = button->bounds();
            controlSurface(area, button->interaction());
            asset("chess-preparation", iconId(Icon::Book), { area.x + 8, area.y + 6, 22, 22 }, false, gold);
            label("內功", Type::metadata, area.x + 36, area.y + 9, gold, 36);
            const auto& team = teams_[side];
            const auto strip = Layout::neigongStrip(area);
            if (displayTextAdvance(team.skillNames, Type::metadata) <= strip.w)
                label(team.skillNames, Type::metadata, strip.x, area.y + 9, ink, strip.w);
            else
            {
                const int count = int(team.skills.size());
                const int shown = Layout::neigongIcons(strip.w, count);
                for (int i = 0; i < shown; ++i)
                    asset("chess-magic-icons", team.skills[i]->iconId,
                        {strip.x + i * Layout::skillStep, strip.y + 3, 28, 28});
                if (shown < count)
                    label(std::format("+{}", count - shown), Type::metadata, strip.x + shown * Layout::skillStep,
                        area.y + 9, gold, strip.w - shown * Layout::skillStep);
            }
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
            return !(drag_ && drag_->dragging) && isInputOwner() && !usesKeyboardFocus() && pointer.hasMouseHover()
                && area.contains(pointer.logicalPointerUiPosition());
        };
        for (int i = 0; i < static_cast<int>(teams_[side].units.size()); ++i)
        {
            const auto& unit = *teams_[side].units[i];
            const auto& stats = *unit.initializedCombatStats;
            const auto row = Layout::row(side, i, rowCount_);
            if (side == 0 && drag_ && drag_->dragging && (i == drag_->source || i == drag_->dropTarget))
            {
                panel(row.x, row.y, row.w, row.h, activeFill);
                UIRenderer::getInstance()->drawRoundedRect(i == drag_->dropTarget ? gold : context,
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
        const auto& team = teams_[side];
        for (int i = 0; i < team.badges.size() && team.firstBadge + i < combos.size(); ++i)
        {
            const auto& combo = combos[team.firstBadge + i];
            const auto rect = team.badges[i]->bounds();
            const bool synHovered = hovered(rect);
            if (synHovered) controlSurface(rect, { .hovered = true });
            const auto& definition = comboDefinition(session_.content(), combo.comboId);
            loadedAsset("chess-synergies", definition.iconId, {rect.x + 2, rect.y + 3, 24, 24});
            label(chessBattleComboCount(combo), 15, rect.x + 28, rect.y + 7, synHovered ? gold : positive, 40);
        }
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
        return showChessCharacterDialog(ui,
            buildChessBattleCharacterPresentation(session_.content(), *teams_[side].units[row], synergies(side)),
            comboSource(side), equipmentSlot);
    }

    UiTask<> showNeigong(UiFlow ui, int side)
    {
        ChessSelection list{.title = side == 0 ? "我方內功" : "敵方內功",
            .layout = ChessSelectionLayout::Neigong, .browseOnly = true};
        for (const auto* skill : teams_[side].skills) list.cards.push_back(chessNeigongCard(*skill, true));
        co_await runChessSelection(ui, std::move(list));
    }
};

}

BattleAssetPreparation::BattleAssetPreparation(const ChessGameSession& session, bool autoStart) : autoStart_(autoStart)
{
    prefetch_.emplace();
    prefetch_->texture("chess-preparation");
    const auto& roster = session.state().preparedBattle->units;
    for (const auto& unit : roster)
    {
        const auto& role = *session.content().role(unit.roleId);
        if (role.FighterID >= 0) fighters_.insert(fightTextureGroup(role.FighterID));
        if (role.HeadID >= 0) prefetch_->texture("head", role.HeadID);
        if (unit.weaponItemId >= 0) prefetch_->texture("item", unit.weaponItemId);
        if (unit.armorItemId >= 0) prefetch_->texture("item", unit.armorItemId);
    }
    for (const auto& learned : session.state().preparedBattle->obtainedNeigongIdsByTeam)
        for (const auto& skill : session.content().neigong())
            if (learned.contains(skill.magicId)) prefetch_->texture("chess-magic-icons", skill.iconId);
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
    std::set<int> fighterIds;
    for (const auto& unit : analysis.units)
    {
        portraits.emplace("head", unit.headId);
        if (unit.weaponItemId >= 0) portraits.emplace("item", unit.weaponItemId);
        if (unit.armorItemId >= 0) portraits.emplace("item", unit.armorItemId);
        fighterIds.insert(unit.fighterId);
    }
    for (int side = 0; side < 2; ++side)
    {
        const auto& learned = session.state().preparedBattle->obtainedNeigongIdsByTeam[side];
        for (const auto& skill : session.content().neigong())
            if (learned.contains(skill.magicId)) portraits.emplace("chess-magic-icons", skill.iconId);
        for (const auto& combo : (side == 0 ? analysis.allySynergies : analysis.enemySynergies))
            portraits.emplace("chess-synergies", comboDefinition(session.content(), combo.comboId).iconId);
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
    for (const int fighterId : fighterIds) prefetch_->texture(fightTextureGroup(fighterId));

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
    // Publish each fighter independently. Keep a barrier before combat frames
    // so the formation can be edited as soon as all idle poses are visible.
    for (const int fighterId : fighterIds)
        addFightIdleFrames(loads_, fightTextureGroup(fighterId), [&battle, fighterId] { battle.revealFighters(fighterId); });
    loads_.flushAtlas();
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
    for (const int fighterId : fighterIds)
        loads_.addTextureGroup("棋子動作", fightTextureGroup(fighterId));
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
            const auto choice = co_await ui.run(view);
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
