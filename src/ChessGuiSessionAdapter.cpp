#include "ChessGuiSessionAdapter.h"
#include "ChessNeigong.h"
#include "ChessEquipment.h"
#include "ChessBattleMapDefinition.h"
#include "ChessItemDefinition.h"
#include "ChessRoleDefinition.h"
#include "Save.h"
#include "UIRenderer.h"
#include "UiFlow.h"
#include "UiScreen.h"

#include "Audio.h"
#include "BattleLogPresenter.h"
#include "BattleLogView.h"
#include "BattleSceneHades.h"
#include "BattleStatsView.h"
#include "BattlefieldData.h"
#include "Button.h"
#include "ChessBattleAnalysis.h"
#include "ChessBattleOverview.h"
#include "ChessCatalogQueries.h"
#include "ChessCombo.h"
#include "ChessRewardRules.h"
#include "ChessEffectDescription.h"
#include "ChessVfxIds.h"
#include "ChessExpeditionSummary.h"
#include "ChessGameGuide.h"
#include "ChessGuiBattleFlow.h"
#include "ChessManagementRules.h"
#include "ChessMenuFormatting.h"
#include "ChessPreparationScreen.h"
#include "ChessPreparedBattleAnalysis.h"
#include "ChessPresentationHelpers.h"
#include "ChessProgressionRules.h"
#include "ChessPvp.h"
#include "ChessSelectionScreen.h"
#include "ChessSessionCheckpoint.h"
#include "ChessStandaloneBattle.h"
#include "ChessSystemSettingsMenu.h"
#include "ChessUiCommon.h"
#include "ChessUiStyle.h"
#include "Engine.h"
#include "ExternalJsonFileTransfer.h"
#include "GameSave.h"
#include "GameUtil.h"
#include "InputBox.h"
#include "ScenePreloader.h"
#include "SubScene.h"
#include "StringUtil.h"
#include "UiGeometry.h"
#include "Talk.h"
#include "TextureManager.h"
#include "UISave.h"
#include "battle/BattlePresentationVisuals.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace KysChess
{

namespace
{

const char* tierLabel(int tier)
{
    static constexpr std::array<const char*, 5> labels{
        "一費", "二費", "三費", "四費", "五費",
    };
    return labels[std::clamp(tier, 1, 5) - 1];
}

Color effectCatalogSourceColor(ChessEffectCatalogSource source)
{
    switch (source)
    {
    case ChessEffectCatalogSource::Magic: return {255, 140, 255, 255};
    case ChessEffectCatalogSource::Equipment: return {255, 220, 100, 255};
    case ChessEffectCatalogSource::EquipmentSynergy: return {255, 170, 100, 255};
    case ChessEffectCatalogSource::Neigong: return {120, 255, 160, 255};
    case ChessEffectCatalogSource::ComboThreshold: return {130, 210, 255, 255};
    }
    std::unreachable();
}

ChessSelectionImage effectCatalogImage(const ChessGameContent& content, const ChessEffectCatalogEntry& entry)
{
    switch (entry.source)
    {
    case ChessEffectCatalogSource::Magic:
        for (const auto& [id, item] : content.items())
            if (item.magicId == entry.sourceId) return {"item", id};
        switch (entry.sourceId)
        {
        case 126: // 五郎棍法
        case 127: // 青囊奇術
        case 133: // 一氣化三清
        case 134: // 浣花流水劍
        case 137: // 赤練神掌
            return {"chess-magic-icons", entry.sourceId};
        }
        return chessSelectionIcon(ChessUiStyle::Icon::Spark);
    case ChessEffectCatalogSource::Equipment:
    case ChessEffectCatalogSource::EquipmentSynergy:
        return {"item", entry.sourceId};
    case ChessEffectCatalogSource::Neigong: return {"item", neigongDefinition(content, entry.sourceId).itemId};
    case ChessEffectCatalogSource::ComboThreshold: return {"chess-synergies", comboDefinition(content, entry.sourceId).iconId};
    }
    std::unreachable();
}

std::string lateBloomerBattleFeedback(const ChessGameSession& session, const ChessActionResult& result)
{
    std::string message;
    for (const auto& event : result.events)
        if (event.type == ChessSemanticEventType::LateBloomerEvolved)
            message += std::format("{}突破四星！\n", session.content().role(event.secondaryId)->Name);
    message += ChessProgressionRules::lateBloomerReminder(session.state(), session.content());
    return message;
}

[[nodiscard]] UiTask<void> showBattleCompletionMessage(UiFlow& ui, const ChessGameSession& session, const ChessActionResult& result, std::string message)
{
    const auto feedback = lateBloomerBattleFeedback(session, result);
    if (!feedback.empty()) message += "\n\n" + feedback;
    co_await showChessMessage(ui, message, 32, true);
}

[[nodiscard]] UiTask<void> showCampaignVictoryFeedback(UiFlow& ui,
                                                       const ChessGameSession& session,
                                                       const ChessActionResult& result,
                                                       int oldLevel)
{
    const auto gold = std::ranges::find(
        result.events,
        ChessSemanticEventType::GoldAwarded,
        &ChessSemanticEvent::type);
    const auto experience = std::ranges::find(
        result.events,
        ChessSemanticEventType::ExperienceAwarded,
        &ChessSemanticEvent::type);
    assert(gold != result.events.end() && experience != result.events.end());
    const int comboBonus = gold->value - gold->primaryId - gold->secondaryId;
    const auto& state = session.state();
    const auto& balance = session.content().balance();
    const std::string levelMessage = state.level > oldLevel
        ? std::format(" 升級！等級{}", state.level + 1)
        : std::string{};
    const bool nextIsBoss = balance.bossInterval > 0
        && (state.fight + 1) % balance.bossInterval == 0;
    const std::string nextInformation = state.campaignComplete
        ? " 通關！"
        : nextIsBoss
            ? std::format(" 下一關：第{}關(Boss)", state.fight + 1)
            : std::format(" 下一關：第{}關", state.fight + 1);
    const std::string interestMessage = gold->secondaryId > 0
        ? std::format("(利息+${})", gold->secondaryId)
        : std::string{};
    const std::string comboMessage = comboBonus > 0
        ? chessVictoryComboBonusText(session.content(), *gold, comboBonus)
        : std::string{};
    co_await showBattleCompletionMessage(ui, session, result, std::format("勝利！獲得${}{}{} 經驗+{}{}{}", gold->primaryId, interestMessage, comboMessage, experience->value, levelMessage, nextInformation));
}

std::function<void(int, UiRect)> makeBattleMapPreviewPanel(
    const ChessGameSession& session,
    std::vector<int> mapIds)
{
    return [&session, mapIds = std::move(mapIds)](int row, UiRect panelFrame)
    {
        if (row < 0 || row >= static_cast<int>(mapIds.size()))
        {
            return;
        }
        const int mapId = mapIds[row];
        const auto map = session.content().battleMaps().find(mapId);
        assert(map != session.content().battleMaps().end());
        const auto battlefield = session.content().battlefields().find(map->second.battlefieldId);
        const BattlefieldData terrain(
            battlefield == session.content().battlefields().end() ? nullptr : &battlefield->second);
        const auto& allyPositions = map->second.teammatePositions;
        const auto& enemyPositions = map->second.enemyPositions;

        PanelTextCursor cursor{Font::getInstance(), panelFrame.x + 12, panelFrame.y + 10};
        cursor.line(chessBattleMapDisplayName(session.content(), mapId), 25, ChessUiStyle::gold, 4);
        cursor.line(
            std::format(
                "我方上限{}　敵軍上限{}",
                allyPositions.size(), enemyPositions.size()),
            18,
            ChessUiStyle::ink,
            6);

        assert(!allyPositions.empty() || !enemyPositions.empty());
        int minimumX = BattlefieldData::CoordinateCount - 1;
        int maximumX = 0;
        int minimumY = BattlefieldData::CoordinateCount - 1;
        int maximumY = 0;
        const auto include = [&](const ChessBattleMapPosition& point) {
            minimumX = std::min(minimumX, point.x);
            maximumX = std::max(maximumX, point.x);
            minimumY = std::min(minimumY, point.y);
            maximumY = std::max(maximumY, point.y);
        };
        for (const auto& point : allyPositions) include(point);
        for (const auto& point : enemyPositions) include(point);
        constexpr int padding = 3;
        minimumX = std::max(0, minimumX - padding);
        maximumX = std::min(BattlefieldData::CoordinateCount - 1, maximumX + padding);
        minimumY = std::max(0, minimumY - padding);
        maximumY = std::min(BattlefieldData::CoordinateCount - 1, maximumY + padding);

        const int columns = maximumX - minimumX + 1;
        const int rows = maximumY - minimumY + 1;
        const int availableWidth = panelFrame.w - 24;
        const int availableHeight = panelFrame.y + panelFrame.h - cursor.y - 10;
        const int halfWidth = std::max(2, std::min(
            availableWidth / std::max(2, columns + rows + 2),
            availableHeight * 2 / std::max(2, columns + rows + 2)));
        const int halfHeight = std::max(1, halfWidth / 2);
        const int originX = panelFrame.x + panelFrame.w / 2;
        const int originY = cursor.y + halfHeight + std::max(
            0,
            (availableHeight - (columns + rows) * halfHeight) / 2);
        const auto contains = [](const auto& positions, int x, int y) {
            return std::ranges::contains(positions, ChessBattleMapPosition{x, y});
        };
        const auto drawDiamond = [](int centerX, int centerY, int halfW, int halfH, Color color) {
            for (int offsetY = -halfH; offsetY <= halfH; ++offsetY)
            {
                const float scale = 1.0f - static_cast<float>(std::abs(offsetY)) / static_cast<float>(halfH + 1);
                const int span = std::max(1, static_cast<int>(std::round(halfW * scale)));
                UIRenderer::getInstance()->fillColor(color, centerX - span, centerY + offsetY, span * 2 + 1, 1);
            }
        };
        for (int y = minimumY; y <= maximumY; ++y)
        {
            for (int x = minimumX; x <= maximumX; ++x)
            {
                Color color = terrain.canWalk(x, y)
                    ? Color{90, 120, 80, 255}
                    : Color{75, 68, 58, 255};
                if (contains(enemyPositions, x, y)) color = {220, 90, 90, 255};
                if (contains(allyPositions, x, y)) color = {90, 190, 235, 255};
                const int localX = x - minimumX;
                const int localY = y - minimumY;
                drawDiamond(
                    originX + (localX - localY) * halfWidth,
                    originY + (localX + localY) * halfHeight,
                    halfWidth,
                    halfHeight,
                    color);
            }
        }
    };
}

ChessSelectionItem roleCard(const ChessGameContent& content, const ChessSessionState& state,
    int roleId, int star = 1, int instanceId = -1,
    ChessCharacterContext context = ChessCharacterContext::Catalogue)
{
    auto character = buildChessCharacterPresentation(content, state, roleId, star, instanceId, context);
    const auto costLabel = chessPieceCostLabel(character.printedCost, character.cost);
    ChessSelectionItem item{
        .title = character.name,
        .subtitle = context == ChessCharacterContext::BackboneOpening ? std::string{} : character.context,
        .badge = instanceId < 0 && character.cost != character.printedCost
            ? costLabel : std::format("{} · {}星", costLabel, character.star),
        .image = {"head", character.headId},
        .accent = chessPieceTierColor(character.cost),
        .category = context == ChessCharacterContext::BackboneOpening
            ? std::format("原{}費", character.printedCost) : std::format("{}費", character.cost),
        .key = instanceId < 0 ? std::format("role:{}", roleId) : std::format("piece:{}:{}", instanceId, star),
    };
    item.character = std::move(character);
    item.comboSource = [&content, &state] { return ChessComboBrowseData{&content, &state}; };
    return item;
}

ChessSelection banSelection(const ChessGameSession& session, const std::vector<int>& roles, std::string status, bool full = false)
{
    ChessSelection data{.actionLabel = "封禁", .headerNote = std::move(status) + " · 雙擊棋子或選取後按封禁 · 本局永久",
        .doubleClickConfirms = true};
    for (int id : roles)
    {
        auto card = roleCard(session.content(), session.state(), id, 1, -1, ChessCharacterContext::RunPool);
        card.actionEnabled = !card.character->banned && !full;
        card.subtitle = card.character->banned ? "已封禁 · 本局永久" : full ? "封禁名額已滿" : "可封禁";
        card.character->context = card.subtitle;
        data.cards.push_back(std::move(card));
    }
    return data;
}

ChessSelectionItem equipmentCard(const ChessGameSession& session, const EquipmentDef& equipment, int instanceId = -1)
{
    const auto metadata = chessEquipmentMetadata(session.content(), equipment.itemId, EffectDescriptionStyle::Full);
    return {
        .title = metadata.name,
        .subtitle = chessEquipmentTypeName(equipment.equipType),
        .badge = chessRewardTierLabel(equipment.tier),
        .image = {"item", equipment.itemId},
        .accent = chessRewardTierColor(equipment.tier),
        .category = chessEquipmentTypeName(equipment.equipType),
        .effectRows = panelTextRowsForEquipment(session.content(), metadata, std::nullopt, session.state().backboneConvertedRoleId),
        .key = instanceId < 0 ? std::format("item:{}", equipment.itemId) : std::format("equipment:{}", instanceId),
    };
}

ChessSelectionItem comboCard(const ChessGameSession& session, const ComboDef& combo)
{
    const auto progress = evaluateChessComboProgress(session.state(), session.content(), combo);
    ChessSelectionItem card{
        .title = combo.name,
        .subtitle = progress.active ? "已啟動" : "",
        .badge = formatChessComboProgressCount(progress),
        .image = {"chess-synergies", combo.iconId},
        .accent = progress.active ? ChessUiStyle::positive : ChessUiStyle::muted,
        .category = progress.active ? "已啟動" : "未啟動",
        .relatedTitle = "羈絆成員",
        .comboSource = [&session] { return ChessComboBrowseData{ &session.content(), &session.state() }; },
        .comboId = combo.id,
    };
    const int threshold = progress.activeThresholdIndex >= 0 ? progress.activeThresholdIndex : 0;
    if (!combo.thresholds.empty())
    {
        const auto& tier = combo.thresholds[threshold];
        card.facts = {{"人數", std::format("{} / {}", progress.effectiveCount, progress.displayTargetCount)}, {"階段", tier.name}};
        card.summary = joinEffectDescriptionRows(describeGameplayEffectsAndManagementRules(
            tier.effects, tier.managementRules, EffectDescriptionStyle::Compact), " · ");
    }
    for (const int id : combo.memberRoleIds)
        if (const auto* role = session.content().role(id)) card.related.push_back({"head", role->HeadID});
    return card;
}

ChessCharacterPresentation inspectRewardLineupUnit(const ChessGameSession& session, int instanceId)
{
    const auto& piece = session.state().roster.at(instanceId);
    return buildChessCharacterPresentation(session.content(), session.state(),
        piece.roleId, piece.star, piece.instanceId, ChessCharacterContext::Owned);
}

UiTask<void> showReadOnlyLineupDrawer(UiFlow ui, const ChessGameSession& session,
    const ChessRewardLineupContext& summary, int initialTab, bool includeBench = true)
{
    const auto& state = session.state();
    const auto& content = session.content();
    const auto comboSource = [&session] { return ChessComboBrowseData{ &session.content(), &session.state() }; };

    std::vector<ChessSelectionItem> tabs;

    using namespace ChessUiStyle;
    constexpr int columnWidth = 606;
    const auto section = [](std::string title, std::string detail, std::string value, Color color = gold)
    {
        return ChessOverviewRow{.text = std::move(title), .color = color, .heading = true,
            .detail = {.text = std::move(detail)}, .cells = ChessOverviewCells{.value = std::move(value)}};
    };
    const auto emptyRow = [] { return ChessOverviewRow{.text = "無", .color = muted}; };

    ChessSelectionItem roster{.title = includeBench ? "出戰與候補" : "出戰", .comboSource = comboSource, .key = "lineup:roster"};
    const auto addRoster = [&](std::string title, const std::vector<ChessRewardLineupUnit>& units)
    {
        ChessOverviewColumn column{.width = columnWidth};
        column.rows.push_back(section(std::move(title), "裝備", "星級"));
        for (const auto& unit : units)
        {
            const auto gear = unit.equipmentNames();
            column.rows.push_back({
                .text = unit.name, .color = chessPieceTierColor(unit.cost),
                .inspect = [&session, id = unit.instanceId] { return inspectRewardLineupUnit(session, id); },
                .detail = {.text = gear.empty() ? "—" : gear},
                .cells = ChessOverviewCells{.image = {"head", unit.headId},
                    .value = std::format("{}★", unit.star), .valueColor = gold},
            });
        }
        if (units.empty()) column.rows.push_back(emptyRow());
        roster.overview.push_back(std::move(column));
    };
    addRoster(std::format("出戰  {}/{}", summary.deployed.size(), summary.deployedLimit), summary.deployed);
    if (includeBench) addRoster(std::format("候補  {}", summary.bench.size()), summary.bench);
    tabs.push_back(std::move(roster));

    ChessSelectionItem combos{.title = "羈絆", .comboSource = comboSource, .key = "lineup:combos"};
    for (const bool active : {true, false})
    {
        ChessOverviewColumn column{.width = columnWidth};
        const auto count = std::ranges::count(summary.synergies, active, &ChessRewardLineupSynergy::active);
        column.rows.push_back(section(std::format("{}  {}", active ? "已啟動" : "未啟動", count),
            "出戰成員", "計點", active ? gold : muted));
        for (const auto& synergy : summary.synergies)
        {
            if (synergy.active != active) continue;
            auto members = chessPieceNames(content, synergy.memberRoleIds, state.backboneConvertedRoleId);
            if (members.text.empty()) members.text = "—";
            column.rows.push_back({
                .text = synergy.name, .color = active ? gold : ink,
                .detail = std::move(members),
                .cells = ChessOverviewCells{.image = {"chess-synergies", synergy.iconId},
                    .value = synergy.count, .valueColor = active ? positive : muted, .comboId = synergy.comboId},
            });
        }
        if (!count) column.rows.push_back(emptyRow());
        combos.overview.push_back(std::move(column));
    }
    tabs.push_back(std::move(combos));

    ChessSelectionItem build{.title = "內功與裝備", .key = "lineup:build"};
    ChessOverviewColumn neigongs{.width = columnWidth};
    neigongs.rows.push_back(section(std::format("內功  {}", state.obtainedNeigongIds.size()), "效果", "品階"));
    for (const auto& neigong : content.neigong())
    {
        if (!state.obtainedNeigongIds.contains(neigong.magicId)) continue;
        const auto color = chessRewardTierColor(neigong.tier);
        neigongs.rows.push_back({
            .text = neigong.name, .color = color,
            .detail = {.text = joinEffectDescriptionRows(describeGameplayEffects(neigong.effects, EffectDescriptionStyle::Compact), " · ")},
            .cells = ChessOverviewCells{.image = {"item", neigong.itemId},
                .value = chessRewardTierLabel(neigong.tier), .valueColor = color},
        });
    }
    if (state.obtainedNeigongIds.empty()) neigongs.rows.push_back(emptyRow());

    ChessOverviewColumn equipment{.width = columnWidth};
    for (const bool equipped : {true, false})
    {
        if (!equipped && !includeBench) break;
        const auto start = equipment.rows.size();
        equipment.rows.push_back(section(equipped ? "已裝備" : "行囊", equipped ? "持有者" : "品階", "類型"));
        for (const auto& [instanceId, eq] : state.equipmentInventory)
        {
            if ((eq.assignedChessInstanceId >= 0) != equipped) continue;
            const auto* def = equipmentDefinition(content, eq.itemId);
            if (!def) continue;
            PanelTextSourceRow detail;
            if (equipped)
            {
                const auto* holder = rosterPiece(state, eq.assignedChessInstanceId);
                const auto* role = holder ? content.role(holder->roleId) : nullptr;
                if (!role || (!includeBench && !holder->deployed)) continue;
                detail.appendPiece(role->Name, content.effectiveTier(holder->roleId, state.backboneConvertedRoleId));
                detail.text += std::format("  {}★", holder->star);
            }
            else detail.text = chessRewardTierLabel(def->tier);
            equipment.rows.push_back({
                .text = chessItemDisplayName(content, eq.itemId), .color = chessRewardTierColor(def->tier),
                .detail = std::move(detail),
                .cells = ChessOverviewCells{.image = {"item", eq.itemId},
                    .value = chessEquipmentTypeName(def->equipType)},
            });
        }
        const auto count = equipment.rows.size() - start - 1;
        equipment.rows[start].text += std::format("  {}", count);
        if (!count) equipment.rows.push_back(emptyRow());
    }
    build.overview.push_back(std::move(neigongs));
    build.overview.push_back(std::move(equipment));
    tabs.push_back(std::move(build));

    co_await runChessSelection(ui, "目前陣容", {.cards = std::move(tabs), .layout = ChessSelectionLayout::Tabbed,
        .initialItem = std::clamp(initialTab, 0, 2)});
}

ChessSelectionLineupPanel buildRewardLineupContext(const ChessGameSession& session, int defaultDrawerTab)
{
    return {
        .context = buildChessRewardLineupContext(session.state(), session.content()),
        .defaultDrawerTab = defaultDrawerTab,
        .inspectUnit = [&session](int id) { return inspectRewardLineupUnit(session, id); },
        .openDrawer = [&session](UiFlow ui, const ChessRewardLineupContext& lineup, int tab) {
            return showReadOnlyLineupDrawer(std::move(ui), session, lineup, tab);
        },
        .comboSource = [&session] { return ChessComboBrowseData{&session.content(), &session.state()}; },
    };
}

std::string_view pvpSaveValidationStep(ChessPvpSaveError error)
{
    switch (error)
    {
    case ChessPvpSaveError::None: return "完成驗證";
    case ChessPvpSaveError::Malformed: return "解析檢查點";
    case ChessPvpSaveError::VersionMismatch: return "檢查遊戲版本";
    case ChessPvpSaveError::HardModeRequired: return "檢查困難模式";
    case ChessPvpSaveError::ReplayVerificationFailed: return "驗證重播";
    case ChessPvpSaveError::UnrepresentableSnapshot: return "檢查穩定決策邊界";
    case ChessPvpSaveError::SnapshotStateMismatch: return "比對快照狀態";
    case ChessPvpSaveError::SnapshotRandomMismatch: return "比對隨機狀態";
    case ChessPvpSaveError::SnapshotHashMismatch: return "比對存檔完整性";
    case ChessPvpSaveError::InvalidFormation: return "檢查陣形";
    case ChessPvpSaveError::NoDeployedPieces: return "檢查出戰棋子";
    case ChessPvpSaveError::DeploymentLimitExceeded: return "調整出戰人數";
    }
    std::unreachable();
}

UiTask<std::optional<ChessPvpComposition>> verifyPvpCheckpoint(UiFlow& ui,
    const ChessGameSession& session, std::string_view payload, bool importing)
{
    struct Progress : UiScreen<bool>
    {
        ChessPvpSaveVerifier verifier;
        const char* target;

        Progress(const ChessGameSession& session, std::string_view payload, const char* target) :
            UiScreen(UiLayer::Dialog), verifier(session.sharedContent(), payload), target(target)
        {
            onBack(resultAction(false));
            auto* cancel = addChild<Button>("取消驗證", UiRect{530, 635, 220, 50}, 24);
            cancel->onClick(backAction());
            cancel->focus();
        }

        void draw() override
        {
            using namespace ChessUiStyle;
            panel(320, 12, 640, 54);
            panel(250, 500, 780, 195);
            controlLabel({320, 12, 640, 54}, std::format("離線對戰  >  驗證{}", target), 24, context);
            controlLabel({250, 510, 780, 42}, std::format("正在驗證{}…", target), 28, gold);
            const auto total = verifier.totalActionCount(), done = verifier.completedActionCount();
            controlLabel({250, 552, 780, 34}, std::format("操作 {} / {}", std::min(total, done + 1), total), 22, ink);
            panel(390, 595, 500, 20, quietFill);
            if (done) panel(390, 595, int(500 * done / total), 20, gold);
        }
    } view(session, payload, importing ? "對手存檔" : "我的存檔");
    auto verify = [&]() -> UiTask<> {
        while (!view.verifier.finished())
        {
            co_await ui.nextAnimationTick();
            view.verifier.step(160, 2400);
        }
        view.complete(true);
    };
    if (!co_await ui.run(view, verify())) co_return std::nullopt;
    auto result = view.verifier.takeResult();
    if (result.valid) co_return std::move(result.composition);

    const char* operation = importing ? "匯入" : "匯出前";
    LOG("[離線對戰存檔驗證] {}失敗（步驟：{}）：{}\n", operation, pvpSaveValidationStep(result.error), result.message);
    co_await showChessMessage(ui, std::format("{}驗證失敗：{}", operation, result.message), 28);
    co_return std::nullopt;
}

UiTask<std::optional<ChessPvpComposition>> importPvpCheckpoint(UiFlow& ui, const ChessGameSession& session)
{
    auto transfer = co_await ExternalJsonFileTransfer::importJson(ui, "匯入對手存檔");
    if (transfer.status == ExternalJsonTransferStatus::Completed)
        co_return co_await verifyPvpCheckpoint(ui, session, transfer.text, true);
    if (transfer.status == ExternalJsonTransferStatus::Error)
        co_await showChessMessage(ui, std::format("匯入失敗：{}", transfer.error), 28);
    co_return std::nullopt;
}

std::string pvpExportFilename()
{
    const auto now = std::chrono::system_clock::now();
    const std::time_t value = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &value);
#else
    localtime_r(&value, &local);
#endif
    return std::format(
        "kys-opponent-{:04}-{:02}-{:02}-{:02}-{:02}.json",
        local.tm_year + 1900,
        local.tm_mon + 1,
        local.tm_mday,
        local.tm_hour,
        local.tm_min);
}

UiTask<bool> exportPvpCheckpoint(UiFlow& ui, const ChessGameSession& session)
{
    const auto revision = std::uint64_t(std::chrono::system_clock::now().time_since_epoch().count());
    const auto payload = ChessSessionCheckpoint::capture(session, revision, "離線對戰匯出").serializeJson();
    if (payload.empty())
    {
        LOG("[離線對戰存檔匯出] 失敗（步驟：序列化檢查點）：未產生 JSON 內容\n");
        co_await showChessMessage(ui, "匯出失敗：無法序列化目前的存檔", 28);
        co_return false;
    }
    if (!co_await verifyPvpCheckpoint(ui, session, payload, false)) co_return false;
    const auto transfer = co_await ExternalJsonFileTransfer::exportJson(ui,
        "匯出離線對戰檢查點", pvpExportFilename(), payload);
    if (transfer.status == ExternalJsonTransferStatus::Error)
    {
        LOG("[離線對戰存檔匯出] 失敗（步驟：寫出外部檔案）：{}\n", transfer.error);
        co_await showChessMessage(ui, std::format("匯出失敗：{}", transfer.error), 28);
    }
    co_return transfer.status == ExternalJsonTransferStatus::Completed;
}

std::uint32_t nextPvpBattleSeed()
{
    static std::uint32_t previous = static_cast<std::uint32_t>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
    return ++previous;
}

// Both formations use the same map coordinates, slot bounds and labels. Only the local side accepts input.
using SlotFrames = std::array<UiRect, kChessFormationSlotCount>;
SlotFrames formationFrames(const std::array<Point, kChessFormationSlotCount>& positions, int left)
{
    const auto [x0, x1] = std::ranges::minmax(positions, {}, &Point::x);
    const auto [y0, y1] = std::ranges::minmax(positions, {}, &Point::y);
    SlotFrames frames;
    for (int i = 0; i < kChessFormationSlotCount; ++i)
    {
        const auto& p = positions[i];
        frames[i] = {left + (p.x - x0.x) * (535 - 145) / (x1.x - x0.x),
            158 + (p.y - y0.y) * (252 - 54) / (y1.y - y0.y), 145, 54};
    }
    return frames;
}

struct OfflineBattle : UiScreen<bool>
{
    const ChessGameContent& content;
    ChessPvpComposition local;
    std::optional<ChessPvpComposition> opponent;
    std::uint32_t seed = nextPvpBattleSeed();
    std::string status;
    int selected = -1;
    Button* back{};
    const SlotFrames home = formationFrames(ChessPvpMapLayout::localFormation(), 45);
    const SlotFrames away = formationFrames(ChessPvpMapLayout::opponentFormation(), 700);
    std::array<UiRegion*, kChessFormationSlotCount> slots{};

    explicit OfflineBattle(const ChessGameSession& session) :
        content(session.content()), local(extractChessPvpComposition(session))
    {
        setFocusNavigation(UiFocusDirection::Spatial);
        for (int i = 0; i < kChessFormationSlotCount; ++i) slots[i] = addChild<UiRegion>(home[i]);
        onBack([this] { if (std::exchange(selected, -1) < 0) complete(false); });
    }

    void layout() override { back->text = selected < 0 ? "返回" : "取消選取"; }

    void drawTeam(const ChessPvpComposition* team, bool rival)
    {
        using namespace ChessUiStyle;
        const int left = rival ? 700 : 45;
        panel(left - 8, 150, 551, 268, quietFill);
        controlLabel({left, 76, 535, 40}, rival ? "對手陣形" : "我的陣形", 24, rival ? negative : context);
        label(rival ? "← 前線" : "後方", 18, left + 38, 127, muted, 125);
        label("中陣", 18, left + 236, 127, muted, 125);
        label(rival ? "後方" : "前線 →", 18, left + 420, 127, muted, 110);
        if (!team)
        {
            controlLabel({left, 158, 535, 252}, "尚未匯入對手存檔", 24, muted);
            return;
        }
        for (int i = 0; i < kChessFormationSlotCount; ++i)
        {
            const int id = team->formationSlots[i];
            auto state = rival ? ControlState{} : slots[i]->interaction();
            state.selected = !rival && selected == i;
            state.action = id >= 0;
            auto text = std::format("{:02} ", i + 1);
            if (id < 0) text += "空位";
            else
            {
                const auto piece = std::ranges::find(team->pieces, id, &ChessPvpPiece::chessInstanceId);
                assert(piece != team->pieces.end());
                text += std::format("{}★{}", content.role(piece->roleId)->Name, piece->star);
            }
            controlButton((rival ? away : home)[i], text, 18, state, {}, id < 0 ? muted : ink);
        }
    }

    void draw() override
    {
        using namespace ChessUiStyle;
        page("離線對戰");
        panel(24, 76, 572, 398);
        panel(684, 76, 572, 398);
        panel(304, 476, 672, 132);
        panel(16, 620, 1248, 84);
        drawTeam(&local, false);
        drawTeam(opponent ? &*opponent : nullptr, true);
        controlLabel({596, 210, 88, 70}, "VS", 28, gold);
        if (opponent) controlLabel({700, 418, 535, 26}, "已驗證", 20, positive);
        controlLabel({45, 418, 535, 26}, selected < 0 ? "點選兩格交換陣位" :
            std::format("已選第 {} 格，再選一格交換", selected + 1), 20, selected < 0 ? muted : gold);
        controlLabel({45, 444, 535, 26}, std::format("我方出戰 {} 名", local.pieces.size()), 20, ink);
        controlLabel({304, 476, 672, 38}, std::format("戰鬥種子：{}", seed), 22, gold);
        controlLabel({304, 572, 672, 36}, status, 18, positive);
    }

    UiTask<> setSeed(UiFlow& ui, std::string value, const char* message)
    {
        const auto text = StringUtil::trim(value);
        std::uint32_t parsed{};
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);
        if (error != std::errc{} || end != text.data() + text.size())
        {
            co_await showChessMessage(ui, std::format("戰鬥種子必須是 0 至 {} 的整數", std::numeric_limits<std::uint32_t>::max()));
            co_return;
        }
        seed = parsed;
        status = message;
    }

    void bindSeedButtons(UiFlow& ui)
    {
        auto add = [&](int index, const char* title, UiAction action) {
            const auto frame = UiGeometry::gridCell({339, 520, 602, 48}, index, 4, 1, {14, 0});
            addChild<Button>(title, frame)->onClick(std::move(action));
        };
        add(0, "編輯種子", [this, &ui]() -> UiTask<> {
            InputBox input(std::format("目前種子 {}，請輸入新的戰鬥種子：", seed), 26);
            if (auto value = co_await ui.run(input)) co_await setSeed(ui, std::move(*value), "已更新戰鬥種子");
        });
        add(1, "複製種子", [this, &ui]() -> UiTask<> {
            if (SDL_SetClipboardText(std::to_string(seed).c_str())) status = "已複製戰鬥種子";
            else co_await showChessMessage(ui, std::format("無法複製戰鬥種子：{}", SDL_GetError()));
        });
        add(2, "貼上種子", [this, &ui]() -> UiTask<> {
            std::unique_ptr<char, decltype(&SDL_free)> clipboard(SDL_GetClipboardText(), SDL_free);
            if (clipboard) co_await setSeed(ui, clipboard.get(), "已從剪貼簿貼上戰鬥種子");
            else co_await showChessMessage(ui, SDL_GetError());
        });
        add(3, "重擲種子", [this] {
            const auto before = seed;
            do seed = nextPvpBattleSeed(); while (seed == before);
            status = "已重擲戰鬥種子";
        });
    }
};

void autoSavePostBattleGuiState(UiFlow& ui, const ChessGameSession& session, ChessSessionPhase previousPhase)
{
    if (session.isPostBattleAutosavePoint(previousPhase))
    {
        saveGame(ui, Save::AutoSlot);
    }
}

}

ChessActionResult ChessGuiSessionAdapter::submitGuiAction(UiFlow& ui, const ChessAction& action)
{
    const auto previousPhase = session_.state().phase;
    auto result = submitAction(action);
    if (result.accepted)
    {
        if (preparation_) preparation_->onAccepted(action);
        autoSavePostBattleGuiState(ui, session_, previousPhase);
        syncManagementFighterPrefetch();
    }
    return result;
}

void ChessGuiSessionAdapter::clearManagementFighterPrefetch()
{
    managementPrefetch_.reset();
    managementPrefetchedHeadIds_.clear();
}

void ChessGuiSessionAdapter::syncManagementFighterPrefetch()
{
#ifdef __EMSCRIPTEN__
    if (battleEncounterActive_ || session_.state().phase != ChessSessionPhase::Management)
    {
        clearManagementFighterPrefetch();
        return;
    }
    auto headIds = chessBattleManagementPrefetchHeadIds(session_.state(), session_.content());
    if (headIds.empty())
    {
        clearManagementFighterPrefetch();
        return;
    }
    if (managementPrefetch_ && headIds == managementPrefetchedHeadIds_)
    {
        return;
    }
    managementPrefetchedHeadIds_ = std::move(headIds);
    managementPrefetch_.emplace();
    for (const int headId : managementPrefetchedHeadIds_)
    {
        managementPrefetch_->texture(std::format("fight/fight{:03}", headId));
    }
#endif
}

UiTask<> ChessGuiSessionAdapter::showBanManagement(UiFlow& ui)
{
    const auto& state = session_.state();
    const bool forced = state.phase == ChessSessionPhase::RewardChoice;
    const auto reward = forced ? state.pendingRewards.front().id : std::string{};
    std::vector<int> roles;
    if (forced)
        for (const auto& option : state.pendingRewards.front().options) roles.push_back(option.value);
    else roles = chessBanManagementRoleIds(state, session_.content());
    if (roles.empty())
    {
        co_await showChessMessage(ui, "尚未遇到可封禁的棋子；商店出現的角色會收錄到封禁清單");
        co_return;
    }
    const int maximum = ChessManagementRules::maximumBanCount(state, session_.content());
    ChessSelectionPosition position;
    while (!forced || (state.phase == ChessSessionPhase::RewardChoice && state.pendingRewards.front().id == reward))
    {
        const int count = int(state.bannedRoleIds.size());
        const int remaining = forced ? state.pendingRewards.front().parameter : std::max(0, maximum - count);
        auto data = banSelection(session_, roles, forced
            ? std::format("≤{}費 · 剩餘 {}/{}", state.pendingRewards.front().eligibleTiers.front(), remaining,
                state.pendingRewards.front().choiceCount)
            : std::format("已禁 {}/{} · 剩餘 {}", count, maximum, remaining), !forced && !remaining);
        if (forced)
        {
            if (!state.roster.empty()) data.lineup = buildRewardLineupContext(session_, 0);
            data.backLabel = "放棄剩餘";
            data.backConfirmation = ChessConfirmation{.title = "放棄本次禁棋機會？",
                .accept = std::format("確認放棄剩餘{}次（不會保留）", remaining), .cancel = "繼續選擇", .destructive = true};
        }
        const int choice = co_await runChessSelection(ui, forced ? "禁棋選擇" : "封禁管理", std::move(data), &position);
        if (choice < 0 && !forced) co_return;
        const auto result = submitGuiAction(ui, choice < 0 ? ChessAction{.type = ChessActionType::SkipForcedBans}
            : ChessAction{.type = ChessActionType::AddBan, .roleId = roles[choice]});
        if (!result.accepted) co_await showChessMessage(ui, result.description);
    }
}

UiTask<> ChessGuiSessionAdapter::showEquipmentInventory(UiFlow& ui)
{
    struct Row
    {
        const EquipmentDef* definition;
        const ChessEquipmentInstance* instance{};
        ChessEquipmentMenuOrder order() const { return {instance != nullptr, definition->tier, definition->itemId}; }
    };
    const auto& state = session_.state();
    const auto& content = session_.content();
    ChessSelectionPosition position;
    for (;;)
    {
        std::vector<Row> rows;
        for (const auto& definition : content.equipment())
        {
            const auto start = rows.size();
            for (const auto& [id, instance] : state.equipmentInventory)
                if (instance.itemId == definition.itemId) rows.push_back({&definition, &instance});
            if (rows.size() == start) rows.push_back({&definition});
        }
        std::ranges::stable_sort(rows, chessEquipmentMenuOrderLess, &Row::order);

        ChessSelection data;
        for (const auto& [definition, instance] : rows)
        {
            auto card = equipmentCard(session_, *definition, instance ? instance->instanceId : -1);
            card.subtitle = !instance ? "未持有" : instance->assignedChessInstanceId >= 0 ? "已裝備" : "行囊";
            card.actionEnabled = instance != nullptr;
            data.cards.push_back(std::move(card));
        }
        bool visitShop{};
        if (ChessManagementRules::legendaryShopUnlocked(state, content))
            data.headerTabs.push_back({.label = std::format("神兵商店 ${}", content.balance().legendaryShop.price),
                .choose = [&] { visitShop = true; }, .icon = ChessUiStyle::Icon::Sword});
        const int selected = co_await runChessSelection(ui, "裝備一覽", std::move(data), &position);
        if (visitShop)
        {
            co_await chooseLegendary(ui);
            continue;
        }
        if (selected < 0) co_return;
        if (state.roster.empty())
        {
            co_await showChessMessage(ui, "目前沒有可裝備的棋子");
            continue;
        }

        ChessSelection pieces{.actionLabel = "裝備"};
        for (const auto& [id, piece] : state.roster)
            pieces.cards.push_back(roleCard(content, state, piece.roleId, piece.star, id));
        const int target = co_await runChessSelection(ui, "選擇棋子", std::move(pieces));
        if (target < 0) continue;
        const auto result = submitGuiAction(ui, {.type = ChessActionType::Equip,
            .targetChessInstanceId = std::next(state.roster.begin(), target)->first,
            .equipmentInstanceId = rows[selected].instance->instanceId});
        if (!result.accepted) co_await showChessMessage(ui, result.description);
    }
}

UiTask<> ChessGuiSessionAdapter::chooseLegendary(UiFlow& ui)
{
    const auto& content = session_.content();
    const int price = content.balance().legendaryShop.price;
    std::vector<const EquipmentDef*> legendary;
    for (const auto& definition : content.equipment())
        if (definition.tier == 4) legendary.push_back(&definition);
    ChessSelectionPosition position;
    for (;;)
    {
        ChessSelection data{.shopMode = true};
        for (const auto* definition : legendary)
        {
            auto card = equipmentCard(session_, *definition);
            card.subtitle = std::format("{} 金", price);
            data.cards.push_back(std::move(card));
        }
        const int choice = co_await runChessSelection(ui, std::format("神兵商店　${}", session_.state().money),
            std::move(data), &position);
        if (choice < 0) co_return;
        const int id = legendary[choice]->itemId;
        const auto result = submitGuiAction(ui, {.type = ChessActionType::BuyLegendaryEquipment, .itemId = id});
        if (!result.accepted) co_await showChessMessage(ui, "金錢不足，無法購買神兵");
        else co_await showChessMessage(ui, std::format("消費${}，獲得神兵：{}", price, chessItemDisplayName(content, id)));
    }
}

namespace
{
ChessSelection catalogueRoles(const ChessGameSession& session, bool favoritesOnly)
{
    ChessSelection data{.browseOnly = true};
    auto roles = buildChessPoolBrowseOrder(session.content());
    if (favoritesOnly)
    {
        const auto& favorites = Save::getInstance()->chessFavorites();
        std::erase_if(roles, [&](int id) { return !favorites.contains(id); });
        if (roles.empty())
        {
            data.headerNote = "尚未收藏任何棋子，可在棋子圖鑑或整備商店中點擊書籤收藏";
            return data;
        }

        // The badges, inspector and nested member lists all describe this same one-star lineup.
        data.favoriteLineup = std::make_unique<ChessSessionState>();
        auto& preview = *data.favoriteLineup;
        preview.talent = session.state().talent;
        preview.selectedTalentComboId = session.state().selectedTalentComboId;
        preview.backboneConvertedRoleId = session.state().backboneConvertedRoleId;
        preview.bannedRoleIds = session.state().bannedRoleIds;
        for (int role : roles)
        {
            const int id = int(preview.roster.size()) + 1;
            preview.roster[id] = {.instanceId = id, .roleId = role, .star = 1, .deployed = true};
        }
        for (const auto& [definition, progress] : chessPreparationCombos(preview, session.content()))
            if (progress.effectiveCount > 0) data.headerSynergies.emplace_back(*definition, progress);
    }

    std::set<int> owned;
    for (const auto& [id, piece] : session.state().roster) owned.insert(piece.roleId);
    const auto& state = data.favoriteLineup ? *data.favoriteLineup : session.state();
    for (int id : roles)
    {
        auto card = roleCard(session.content(), state, id);
        card.subtitle = owned.contains(id) ? "已招募 · " : "";
        card.subtitle += favoritesOnly ? "收藏" : "圖鑑預覽";
        card.allowFavorite = true;
        data.cards.push_back(std::move(card));
    }
    return data;
}

ChessSelection catalogueEffects(const ChessGameContent& content)
{
    ChessSelection data{.browseOnly = true};
    for (const auto& entry : chessEffectCatalog(content))
    {
        const auto label = chessEffectCatalogSourceLabel(entry.source);
        data.cards.push_back({
            .title = entry.sourceName,
            .subtitle = std::format("效果 {} / {}", entry.ruleOrdinal, entry.sourceRuleCount),
            .badge = label,
            .image = effectCatalogImage(content, entry),
            .accent = effectCatalogSourceColor(entry.source),
            .category = label,
            .summary = joinEffectDescriptionRows(entry.effects, " · "),
            .effectRows = panelTextRowsForEffectDescription(entry.effects),
            .expandEffectRows = true,
        });
        auto& rows = data.cards.back().effectRows;
        if (!entry.sourceContext.empty())
            rows.insert(rows.begin(), {.text = entry.sourceContext, .spacingAfter = 8});
    }
    return data;
}
}

UiTask<> ChessGuiSessionAdapter::showOverviewMenu(UiFlow& ui)
{
    enum Tab { Combos, Pool, Neigong, Effects, Favorites, Count };
    constexpr std::array labels{"羈絆", "棋子", "內功", "效果", "收藏"};
    static_assert(labels.size() == Count);
    std::array<ChessSelectionPosition, Count> positions;
    const auto& content = session_.content();
    const auto& state = session_.state();
    for (int tab = Combos; tab >= 0;)
    {
        ChessSelection data;
        switch (tab)
        {
        case Combos: data = chessComboSelection({&content, &state}); break;
        case Pool:
        case Favorites: data = catalogueRoles(session_, tab == Favorites); break;
        case Neigong:
            data.browseOnly = true;
            for (const auto& skill : content.neigong())
                data.cards.push_back(chessNeigongCard(skill, state.obtainedNeigongIds.contains(skill.magicId)));
            break;
        case Effects: data = catalogueEffects(content); break;
        }
        int next = -1;
        for (int i = 0; i < Count; ++i)
            data.headerTabs.push_back({labels[i], [&, i] { next = i; }, i == tab});
        co_await runChessSelection(ui, "圖鑑", std::move(data), &positions[tab]);
        tab = next;
    }
}

UiTask<void> ChessGuiSessionAdapter::showOfflineBattle(UiFlow& ui)
{
    const auto readiness = ChessManagementRules::deploymentReadiness(session_.state(), session_.content());
    if (readiness != ChessRuleErrorCode::None)
    {
        co_await showChessMessage(ui, ChessGameSession::errorDescription(readiness));
        co_return;
    }
    if (session_.state().phase != ChessSessionPhase::Management)
    {
        co_await showChessMessage(ui, "離線對戰只能在整備階段使用");
        co_return;
    }
    if (session_.content().difficulty() != Difficulty::Hard)
    {
        co_await showChessMessage(ui, "離線對戰只能使用困難模式進度");
        co_return;
    }

    OfflineBattle screen(session_);
    for (int i = 0; i < kChessFormationSlotCount; ++i)
    {
        screen.slots[i]->onClick([&, i]() -> UiTask<> {
            const int from = std::exchange(screen.selected, -1);
            if (from < 0) screen.selected = i;
            else if (from != i)
            {
                auto ids = screen.local.formationSlots;
                std::swap(ids[from], ids[i]);
                const auto result = submitGuiAction(ui, {.type = ChessActionType::SetFormation, .chessInstanceIds = std::move(ids)});
                if (!result.accepted) co_await showChessMessage(ui, result.description);
                else
                {
                    screen.local = extractChessPvpComposition(session_);
                    screen.status = "陣形已更新";
                }
            }
        });
    }
    screen.bindSeedButtons(ui);
    const auto command = [&](int index, const char* label, bool primary = false) {
        const auto frame = UiGeometry::gridCell({179, 635, 922, 58}, index, 4, 1, {14, 0});
        return screen.addChild<Button>(label, frame, 22, primary);
    };
    command(0, "匯出對戰檢查點")->onClick([&]() -> UiTask<> {
        if (co_await exportPvpCheckpoint(ui, session_)) screen.status = "已匯出離線對戰檢查點";
    });
    auto* importButton = command(1, "匯入對手存檔");
    auto* start = command(2, "對戰", true);
    start->setEnabled(false).onClick(screen.resultAction(true));
    screen.back = command(3, "返回");
    screen.back->onClick(screen.backAction());
    importButton->onClick([&]() -> UiTask<> {
        if (auto rival = co_await importPvpCheckpoint(ui, session_))
        {
            screen.opponent = std::move(*rival);
            screen.selected = -1;
            importButton->text = "匯入／替換對手";
            start->setEnabled(true);
        }
    });

    while (co_await ui.run(screen))
    {
        assert(screen.opponent && ChessManagementRules::formationIsValid(session_.state(), screen.local.formationSlots));
        const auto request = offlinePvpRequest(screen.local, *screen.opponent, session_.state().options, screen.seed);
        std::string error;
        auto build = ChessStandaloneBattle::prepare(session_.sharedContent(), request, error);
        if (!build)
        {
            co_await showChessMessage(ui, error);
            continue;
        }
        const auto campaignState = session_.state();
        const auto campaignRandom = session_.random().state();
        const auto campaignReplaySize = session_.journal().decisions().size();
        auto battleSession = std::move(*build).createSession();
        battleEncounterActive_ = true;
        encounterStarted_.notify();
        clearManagementFighterPrefetch();
        UiScopeExit restore([this] {
            battleEncounterActive_ = false;
            syncManagementFighterPrefetch();
        });
        ChessGuiSessionAdapter battle(*battleSession, {screen.local.talent, screen.opponent->talent});
        co_await battle.runPreparedBattle(ui);
        assert(session_.state() == campaignState);
        assert(session_.random().state() == campaignRandom);
        assert(session_.journal().decisions().size() == campaignReplaySize);
        screen.selected = -1;
    }
}

UiTask<bool> ChessGuiSessionAdapter::loadProgress(UiFlow& ui)
{
    UISave slots(UISave::Mode::Load);
    co_return co_await ui.run(slots);
}

UiTask<> ChessGuiSessionAdapter::saveProgress(UiFlow& ui)
{
    UISave slots(UISave::Mode::Save);
    co_await ui.run(slots);
}

UiTask<bool> ChessGuiSessionAdapter::runSystemMenu(UiFlow& ui)
{
    using namespace ChessUiStyle;
    struct Command : UiRegion
    {
        Command(int row, std::string label, Icon icon)
            : UiRegion({304, 200 + row * 64, 672, 60}), caption(std::move(label)), icon(icon) {}
        std::string caption;
        Icon icon;
        void draw() override
        {
            auto state = interaction();
            state.selected = parent()->focusedChild() == this;
            controlSurface(bounds(), state);
            asset("chess-preparation", iconId(icon), {bounds().x + 20, bounds().y + 18, 24, 24});
            label(caption, 22, bounds().x + 76, bounds().y + 19, ink, bounds().w - 104, 2);
        }
    };
    struct SystemMenu : UiScreen<bool>
    {
        void draw() override
        {
            page("系統選單", {}, Type::sectionTitle);
            panel(288, 188, 704, 344);
        }
    } menu;
    menu.setFocusNavigation(UiFocusDirection::Vertical);
    menu.onBack(menu.resultAction(false));
    const auto add = [&](const char* name, Icon icon, UiAction action) {
        menu.addChild<Command>(menu.getChildCount(), name, icon)->onClick(std::move(action));
    };
    add("讀取進度", Icon::Load, [&]() -> UiTask<> {
        if (co_await loadProgress(ui)) menu.complete(true);
    });
    add("儲存進度", Icon::Save, [&] { return saveProgress(ui); });
    add("系統設定", Icon::Sliders, [&] { return showChessSystemSettings(ui); });
    add("遊戲說明", Icon::Book, [&] { return showGameGuide(ui); });
    add("返回開頭", Icon::Home, [&]() -> UiTask<> {
        if (co_await confirmChessAction(ui, {.title = "返回開頭？", .accept = "返回開頭", .destructive = true}))
        {
            ui.returnToTitle();
            menu.complete(true);
        }
    });
    menu.addChild<Button>("返回", UiRect{1080, 20, 168, 44}, Type::body, false, Icon::Left)
        ->onClick(menu.backAction());
    co_return co_await ui.run(menu);
}

UiTask<void> ChessGuiSessionAdapter::showEnemyReroll(UiFlow& ui)
{
    const int cost = session_.content().balance().enemyRerollCost;
    if (co_await confirmChessAction(ui, {.title = "逆天改命 · 重抽下場敵軍，地圖可能不變",
        .accept = std::format("花費 ${} 重抽", cost)}))
    {
        ChessAction action;
        action.type = ChessActionType::RerollEnemySeed;
        const auto result = submitGuiAction(ui, action);
        if (!result.accepted)
        {
            co_await showChessMessage(ui, std::format("金幣不足，需要${}！", cost));
        }
        else
        {
            co_await showChessMessage(ui, std::format("花費${}逆天改命！下場戰鬥的敵人陣容和隨機種子已改變（地圖不保證改變）", cost));
        }
    }
}

UiTask<void> ChessGuiSessionAdapter::showGameGuide(UiFlow& ui)
{
    const auto sections = buildChessGameGuideSections(session_.content(), session_.state().talent);
    std::vector<ChessSelectionItem> items;
    for (const auto& section : sections)
    {
        ChessSelectionItem item{.title = section.title,
            .subtitle = std::format("本局規則 · {} · {}", chessDifficultyDisplayName(session_.content().difficulty()),
                chessTalentName(session_.state().talent))};
        ChessOverviewColumn column{.width = 1200};
        for (const auto& line : section.lines)
            column.rows.push_back({.color = line.tone == ChessGameGuideLineTone::Highlight ? ChessUiStyle::gold
                : line.tone == ChessGameGuideLineTone::Information ? ChessUiStyle::context : ChessUiStyle::ink,
                .detail = {.text = line.text, .terms = chessEffectTerms(line.text)}});
        item.overview.push_back(std::move(column));
        items.push_back(std::move(item));
    }
    co_await runChessSelection(ui, "遊戲說明", {.cards = std::move(items), .layout = ChessSelectionLayout::Tabbed});
}

UiTask<bool> ChessGuiSessionAdapter::showExpeditionSummary(UiFlow& ui)
{
    const auto lineup = buildChessRewardLineupContext(session_.state(), session_.content());
    co_return co_await showChessExpeditionSummary(ui, session_, lineup, [this, &lineup](UiFlow flow) {
        return showReadOnlyLineupDrawer(std::move(flow), session_, lineup, 0, false);
    });
}

UiTask<> ChessGuiSessionAdapter::chooseChallenge(UiFlow& ui)
{
    const auto& challenges = session_.content().balance().challenges;
    ChessSelectionPosition position;
    for (;;)
    {
        ChessSelection data{.layout = ChessSelectionLayout::Overview, .actionLabel = "挑戰"};
        const auto progress = chessExpeditionProgress(session_.state(), session_.content());
        data.headerNote = "不推進主線 · 僅首勝領獎與累計勝場 · 獎勵依條件提供";
        for (const auto& challenge : challenges)
        {
            const auto& name = challenge.name;
            const bool complete = session_.state().completedChallengeNames.contains(name);
            ChessSelectionItem card{
                .title = challenge.name,
                .subtitle = challenge.description,
                .badge = complete ? "已完成" : "待挑戰",
                .image = chessSelectionIcon(ChessUiStyle::Icon::Mountain),
                .accent = complete ? ChessUiStyle::positive : ChessUiStyle::gold,
                .key = name,
            };
            if (complete)
            {
                card.badgeIcon = ChessUiStyle::Icon::Victory;
                card.actionLabel = "再戰 · 無首勝獎勵";
            }
            const auto metadata = chessChallengeMetadata(session_.content(), challenge);
            auto analysis = std::make_shared<std::optional<ChessPreparedBattleAnalysis>>();
            const auto enemyAnalysis = [this, &challenge, analysis]() -> const ChessPreparedBattleAnalysis& {
                if (!*analysis) *analysis = analyzeChessChallengeEnemies(session_.content(), challenge);
                return **analysis;
            };
            ChessOverviewColumn enemies{.width = 540};
            enemies.rows.push_back({.text = std::format("{} 人", metadata.enemies.size()),
                .color = ChessUiStyle::context, .heading = true,
                .synergies = [this, enemyAnalysis] {
                    std::vector<ChessCharacterEntry> entries;
                    for (const auto& synergy : enemyAnalysis().enemySynergies)
                    {
                        const auto combo = std::ranges::find(session_.content().combos(), synergy.comboId, &ComboDef::id);
                        assert(combo != session_.content().combos().end());
                        entries.push_back({.id = combo->id, .title = combo->name, .value = chessComboCountWithoutStatus(synergy),
                            .imageGroup = "chess-synergies", .imageId = combo->iconId, .active = synergy.active,
                            .tooltip = combo->name});
                    }
                    return entries;
                }});
            for (int i = 0; i < static_cast<int>(metadata.enemies.size()); ++i)
            {
                const auto& enemy = metadata.enemies[i];
                std::string equipment;
                if (enemy.weapon) equipment += " · " + enemy.weapon->name;
                if (enemy.armor) equipment += " · " + enemy.armor->name;
                PanelTextSourceRow description;
                description.appendPiece(enemy.name, session_.content().role(enemy.roleId)->Cost);
                description.text += " " + chessStars(enemy.star) + equipment;
                enemies.rows.push_back({
                    .inspect = [this, enemyAnalysis, i] {
                        const auto& battle = enemyAnalysis();
                        return buildChessBattleCharacterPresentation(session_.content(), battle.units[i], battle.enemySynergies);
                    },
                    .detail = std::move(description)});
            }
            ChessOverviewColumn rewards{.width = 380};
            rewards.rows.push_back({complete ? "首勝獎勵 · 已領取"
                : metadata.rewards.size() > 1 ? "首勝獎勵 · 擇一" : "首勝獎勵",
                complete ? ChessUiStyle::muted : ChessUiStyle::gold, true});
            for (int i = 0; i < static_cast<int>(metadata.rewards.size()); ++i)
                rewards.rows.push_back({std::format("{}. {}", i + 1, metadata.rewards[i]),
                    complete ? ChessUiStyle::muted : ChessUiStyle::ink});
            card.overview = {std::move(enemies), std::move(rewards)};
            card.comboSource = [this, enemyAnalysis]
            {
                const auto& battle = enemyAnalysis();
                return ChessComboBrowseData{
                    .content = &session_.content(),
                    .combos = battle.enemySynergies,
                    .units = battle.units,
                    .team = 1,
                    .title = "敵方羈絆",
                };
            };
            if (!challenge.enemies.empty())
                card.image = {"head", session_.content().role(challenge.enemies.front().roleId)->HeadID};
            data.cards.push_back(std::move(card));
        }
        const auto title = std::format("遠征挑戰　已完成 {}/{}", progress.completed, progress.total);
        const int choice = co_await runChessSelection(ui, title, std::move(data), &position);
        if (choice < 0)
        {
            co_return;
        }

        ChessAction action;
        action.type = ChessActionType::StartChallenge;
        action.challengeName = challenges[choice].name;
        const auto result = submitGuiAction(ui, action);
        if (!result.accepted)
        {
            co_await showChessMessage(ui, result.error == ChessRuleErrorCode::DeploymentRequired ? "請先選擇出戰棋子" : result.description);
            continue;
        }
        co_await runPreparedBattle(ui);
        if (!progress.allComplete() && chessExpeditionProgress(session_.state(), session_.content()).allComplete())
        {
            if (!(co_await showExpeditionSummary(ui))) co_return;
        }
    }
}

namespace
{
ChessSelectionItem challengeRewardCard(const ChessGameContent& content, const ChessRewardOption& option)
{
    using enum BalanceConfig::ChallengeRewardType;
    using ChessUiStyle::Icon;
    const auto type = static_cast<BalanceConfig::ChallengeRewardType>(option.value);
    const int value = option.value2;
    const auto card = [&](std::string title, Icon icon, std::string badge = {}) {
        return ChessSelectionItem{.title = std::move(title), .badge = std::move(badge),
            .image = chessSelectionIcon(icon), .summary = option.id};
    };
    switch (type)
    {
    case Gold: return card(std::format("+{} 金幣", value), Icon::Coin);
    case GetPiece: return card("招募棋子", Icon::Character, std::format("最高{}費", value));
    case GetNeigong: return card("獲得內功", Icon::Cultivation, std::format("最高{}階", value));
    case StarUp1to2:
    case StarUp2to3: return card(type == StarUp1to2 ? "★ → ★★" : "★★ → ★★★", Icon::Up, std::format("最高{}費", value));
    case GetEquipment: return card("獲得裝備", Icon::Bag, std::format("最高{}階", value));
    case GetSpecificEquipment:
        return {.title = chessItemDisplayName(content, value), .image = {"item", value}, .summary = option.id};
    }
    std::unreachable();
}

ChessSelectionItem rewardCard(const ChessGameSession& session, const ChessRewardOption& option)
{
    using enum ChessRewardKind;
    const auto& content = session.content();
    const auto& state = session.state();
    const int id = option.value;
    switch (option.kind)
    {
    case Equipment: return equipmentCard(session, *equipmentDefinition(content, id));
    case InternalSkill: return chessNeigongCard(neigongDefinition(content, id), state.obtainedNeigongIds.contains(id));
    case Piece: return roleCard(content, state, id, 1, -1, ChessCharacterContext::RunPool);
    case BackboneConversion: return roleCard(content, state, id, 1, -1, ChessCharacterContext::BackboneOpening);
    case Synergy: return comboCard(session, comboDefinition(content, id));
    case StarUpgrade:
    {
        const auto& piece = state.roster.at(id);
        return roleCard(content, state, piece.roleId, option.value2, piece.instanceId);
    }
    case ChallengeReward: return challengeRewardCard(content, option);
    case ForcedBan: std::unreachable();
    }
    std::unreachable();
}

std::string rewardFeedback(const ChessGameContent& content, const ChessRewardOption& reward, const ChessActionResult& result)
{
    using enum ChessRewardKind;
    using Type = BalanceConfig::ChallengeRewardType;
    if (reward.kind == Equipment || (reward.kind == ChallengeReward && Type(reward.value) == Type::GetSpecificEquipment))
        return std::format("獲得裝備：{}", chessItemDisplayName(content, reward.kind == Equipment ? reward.value : reward.value2));
    if (reward.kind == ChallengeReward && Type(reward.value) == Type::Gold)
        return std::format("獲得{}金幣！", reward.value2);
    if (reward.kind == InternalSkill) return std::format("獲得內功：{}", neigongDefinition(content, reward.value).name);
    if (reward.kind != Piece && reward.kind != StarUpgrade) return {};

    const auto merged = std::ranges::find(result.events, ChessSemanticEventType::ChessMerged, &ChessSemanticEvent::type);
    assert(reward.kind == Piece || merged != result.events.end());
    const auto& name = content.role(reward.kind == Piece ? reward.value : merged->secondaryId)->Name;
    if (std::ranges::contains(result.events, ChessSemanticEventType::LateBloomerEvolved, &ChessSemanticEvent::type))
        return std::format("{}突破四星！", name);
    if (reward.kind == Piece)
        return merged != result.events.end() ? std::format("{}升星！", name) : std::format("獲得棋子：{}", name);
    int finalStar = reward.value2;
    for (const auto& event : result.events)
        if (event.type == ChessSemanticEventType::ChessMerged) finalStar = std::max(finalStar, event.value);
    return std::format("{}升星至{}★！", name, finalStar);
}
}

UiTask<> ChessGuiSessionAdapter::chooseReward(UiFlow& ui)
{
    using enum ChessRewardKind;
    const auto& state = session_.state();
    const auto& content = session_.content();
    const bool reopening = state.phase == ChessSessionPhase::Management;
    auto pending = reopening ? ChessRewardRules::talentComboChoice(content) : state.pendingRewards.front();
    auto& options = pending.options;
    std::erase_if(options, [&](const auto& option) { return option.goldCost > state.money; });

    ChessSelection data{.actionLabel = "領取", .headerNote = std::format("持有 {} 金", state.money), .backLabel = {}};
    std::string title, alternate;
    switch (pending.kind)
    {
    case BackboneConversion:
    {
        title = "中堅 · 選擇轉換棋子";
        data.headerNote = "本局永久生效 · 確認後開啟商店，棋子仍需透過商店或獎勵取得";
        data.actionLabel = "確認轉換";
        data.backLabel = "維持原棋池";
        data.backConfirmation = ChessConfirmation{.title = "維持原棋池？", .accept = data.backLabel,
            .cancel = "繼續選擇", .description = "本局不轉換棋子，開啟商店後無法更改。", .destructive = true};
        const auto keep = std::ranges::find(options, -1, &ChessRewardOption::value);
        assert(keep != options.end());
        alternate = keep->id;
        options.erase(keep);
        break;
    }
    case Synergy:
        title = "合縱 · 選擇加點羈絆";
        data.headerNote = "選定後本局永久生效 · 稍後可從整備上方的「合縱」選擇";
        data.actionLabel = "確認加點";
        data.backLabel = "稍後選擇";
        if (!reopening) alternate = ChessRewardRules::deferSynergy;
        break;
    case Equipment:
        title = "選擇裝備獎勵";
        std::ranges::stable_sort(options, {}, [&](const auto& option) {
            const auto& gear = *equipmentDefinition(content, option.value);
            return std::tuple{option.goldCost, gear.tier, gear.equipType};
        });
        break;
    case InternalSkill: title = "內功對所有成員自動生效"; break;
    case Piece: title = "選擇棋子"; break;
    case StarUpgrade: title = chessStarUpgradeRewardTitle(state, pending); break;
    case ChallengeReward:
        title = "選擇獎勵";
        if (options.size() <= 3) data.layout = ChessSelectionLayout::ShortChoice;
        break;
    case ForcedBan: std::unreachable();
    }
    if (!state.roster.empty())
    {
        const int tab = pending.kind == Equipment || pending.kind == InternalSkill ? 2 : pending.kind == Synergy ? 1 : 0;
        data.lineup = buildRewardLineupContext(session_, tab);
    }
    if (std::ranges::any_of(options, [](const auto& option) { return option.goldCost > 0; }))
        data.headerNote += " · 免費候選不扣款，額外候選需付費";
    for (const auto& option : options)
    {
        auto& card = data.cards.emplace_back(rewardCard(session_, option));
        card.key = option.id;
        if (pending.kind == BackboneConversion || pending.kind == Synergy) continue;
        if (!card.subtitle.empty()) card.subtitle += " · ";
        card.subtitle += option.goldCost > 0 ? std::format("額外候選 {} 金", option.goldCost) : "免費";
        card.actionLabel = option.goldCost > 0 ? std::format("支付 {} 金", option.goldCost) : "免費領取";
    }
    const int choice = co_await runChessSelection(ui, std::move(title), std::move(data),
        pending.kind == Synergy ? &synergyPosition_ : nullptr);
    if (choice < 0 && reopening) co_return;
    const auto result = submitGuiAction(ui, {.type = ChessActionType::ChooseReward,
        .rewardId = choice < 0 ? alternate : options[choice].id});
    if (!result.accepted) co_await showChessMessage(ui, result.description);
    else if (choice >= 0)
    {
        const auto message = rewardFeedback(content, options[choice], result);
        if (!message.empty()) co_await showChessMessage(ui, message);
        if (pending.kind == Piece && std::ranges::contains(result.events, ChessSemanticEventType::ChessMerged, &ChessSemanticEvent::type))
            playChessUpgradeSound();
    }
}

UiTask<void> ChessGuiSessionAdapter::chooseMap(UiFlow& ui, const ChessLegalActionDescriptor& descriptor)
{
    ChessSelection data;
    data.actionLabel = "前往戰場";
    for (const int mapId : descriptor.candidateIds)
    {
        const auto& map = session_.content().battleMaps().at(mapId);
        data.cards.push_back({.title = chessBattleMapDisplayName(session_.content(), mapId),
            .image = chessSelectionIcon(ChessUiStyle::Icon::Mountain),
            .facts = {{"我方上限", std::to_string(map.teammatePositions.size())},
                {"敵方上限", std::to_string(map.enemyPositions.size())}}});
    }
    data.detailRenderer = makeBattleMapPreviewPanel(session_, descriptor.candidateIds);
    data.backLabel.clear();
    const int choice = co_await runChessSelection(ui, "選擇戰場", std::move(data));
    assert(choice >= 0);
    const auto result = submitGuiAction(ui, {.type = ChessActionType::ChooseMap, .mapId = descriptor.candidateIds[choice]});
    if (!result.accepted) co_await showChessMessage(ui, result.description);
}

UiTask<void> ChessGuiSessionAdapter::runPreparedBattle(UiFlow& ui)
{
    battleEncounterActive_ = true;
    encounterStarted_.notify();
    clearManagementFighterPrefetch();
    UiScopeExit restoreManagementPrefetch([this]
    {
        battleEncounterActive_ = false;
        syncManagementFighterPrefetch();
    });
    std::optional<BattleAssetPreparation> preparation;
    while (session_.state().phase == ChessSessionPhase::BattlePreparation)
    {
        if (!preparation) preparation.emplace(session_);
        const auto legal = session_.legalActions();
        if (const auto map = std::ranges::find(legal, ChessActionType::ChooseMap, &ChessLegalActionDescriptor::type); map != legal.end())
        {
            co_await preparation->duringMapSelection(ui, chooseMap(ui, *map));
            continue;
        }
        assert(session_.state().preparedBattle);
        const auto prepared = *session_.state().preparedBattle;
        const bool repeatedChallenge = prepared.kind == PreparedChessBattleKind::Challenge
            && session_.state().completedChallengeNames.contains(prepared.stableBattleId);
        const int oldLevel = session_.state().level;
        const int battleFight = session_.state().fight;
        ChessActionResult actionResult{ };
        {
            BattleSceneHades battle(session_);
            co_await battle.run(ui, *preparation);
            preparation.reset();
            assert(chessGuiBattleReadyForPostBattle(battle.completedSceneRun(), battle.completedActionResult()));
            assert(!session_.transitionPending());
            auto talents = teamTalents_;
            if (prepared.kind != PreparedChessBattleKind::Standalone)
            {
                talents[0] = session_.state().talent;
            }
            const auto context = prepared.layout == PreparedChessBattleLayout::PvpArena ?
                std::string("演武") :
                prepared.kind == PreparedChessBattleKind::Challenge ?
                std::format("挑戰 · {}", prepared.stableBattleId) :
                prepared.kind == PreparedChessBattleKind::Standalone ? std::string("獨立戰鬥") :
                                                                       std::format("第 {} 關", battleFight + 1);
            BattleStatsView stats(
                battle.makePostBattleSummary(), session_.presentationBattleReport(), session_.content(), prepared, talents,
                std::format("{} · {} · {}", context, chessDifficultyDisplayName(session_.content().difficulty()),
                    chessBattleMapDisplayName(session_.content(), prepared.chosenMapId)));
            co_await ui.run(stats);
            actionResult = *battle.completedActionResult();
        }
        // Preparation stays mounted across battles. Refresh the scene before
        // rewards and autosaving so the next act also saves its new spawn.
        if (session_.state().fight != battleFight && ui.location())
            co_await ui.location()->advanceChessHub(ui);
        autoSavePostBattleGuiState(ui, session_, ChessSessionPhase::BattlePreparation);
        if (prepared.kind == PreparedChessBattleKind::Standalone)
        {
            continue;
        }
        if (session_.state().lastBattleOutcome != Battle::BattleOutcome::PlayerVictory)
        {
            if (session_.state().lastBattleOutcome == Battle::BattleOutcome::Timeout)
            {
                co_await showBattleCompletionMessage(ui, session_, actionResult, std::format("{}。請調整陣容後再試", chessBattleOutcomeDescription(session_.state().lastBattleOutcome)));
            }
            else
            {
                co_await showBattleCompletionMessage(ui, session_, actionResult, prepared.kind == PreparedChessBattleKind::Challenge ? "挑戰失敗！請調整陣容後再試" : "戰鬥失敗！請調整陣容後再試");
            }
            continue;
        }
        if (prepared.kind == PreparedChessBattleKind::Challenge)
        {
            if (repeatedChallenge)
            {
                co_await showBattleCompletionMessage(ui, session_, actionResult, "挑戰勝利！(已領取過獎勵)");
            }
            else
            {
                co_await drainRewards(ui);
                if (!lateBloomerBattleFeedback(session_, actionResult).empty())
                {
                    co_await showBattleCompletionMessage(ui, session_, actionResult, "挑戰勝利！");
                }
            }
            continue;
        }

        co_await drainRewards(ui, true);
        co_await showCampaignVictoryFeedback(ui, session_, actionResult, oldLevel);
        const auto& legendaryShop = session_.content().balance().legendaryShop;
        if (session_.content().balance().talent(session_.state().talent).legendaryShop && legendaryShop.unlockFight > 0 && session_.state().fight == legendaryShop.unlockFight)
        {
            const auto message = std::format(
                "神兵商店已開放\n\n少俠已闖過第{}關。此後可由「神兵」天賦說明或「裝備」進入神兵商店，每件傳說裝備售價${}。",
                legendaryShop.unlockFight, legendaryShop.price);
            co_await showChessMessage(ui, message, 32, true);
        }
        co_await drainRewards(ui);
        if (session_.state().campaignComplete)
        {
            Talk outro(
                chessExpeditionProgress(session_.state(), session_.content()).allComplete() ?
                "少俠果然不凡！珍瓏棋局已破，遠征挑戰也已盡數完成。可在整備查看「遠征戰績」，或再戰各路高手。" :
                "少俠果然不凡！珍瓏棋局已破。若有興趣，可嘗試「遠征挑戰」，那裡有更強的對手等著你。"
                "當然，你也可以嘗試其他羈絆組合，探索更多可能。",
                115);
            co_await ui.run(outro);
        }
    }
    co_await drainRewards(ui);
}

UiTask<void> ChessGuiSessionAdapter::drainRewards(UiFlow& ui, bool stopBeforeForcedBan)
{
    while (session_.state().phase == ChessSessionPhase::RewardChoice)
    {
        if (session_.state().pendingRewards.front().kind == ChessRewardKind::ForcedBan)
        {
            if (stopBeforeForcedBan) co_return;
            co_await showBanManagement(ui);
        }
        else co_await chooseReward(ui);
    }
}

UiTask<> ChessGuiSessionAdapter::enterBattle(UiFlow& ui)
{
    const auto result = submitGuiAction(ui, {ChessActionType::PrepareBattle});
    if (result.accepted) co_await runPreparedBattle(ui);
    else co_await showChessMessage(ui, result.description);
}

UiTask<> ChessGuiSessionAdapter::openExpeditionSummary(UiFlow& ui)
{
    if (co_await showExpeditionSummary(ui)) co_await chooseChallenge(ui);
}

UiTask<void> ChessGuiSessionAdapter::showContextMenu(UiFlow& ui)
{
    // A checkpoint may resume in the last challenge's nested reward choice.
    const auto progress = chessExpeditionProgress(session_.state(), session_.content());
    co_await drainRewards(ui);
    if (!progress.allComplete() && chessExpeditionProgress(session_.state(), session_.content()).allComplete())
        co_await openExpeditionSummary(ui);
    if (!preparation_)
    {
        preparation_ = std::make_unique<ChessPreparationScreen>(session_, *this);
    }
    syncManagementFighterPrefetch();
    auto& view = *preparation_;
    auto warm = [&]() -> UiTask<void> {
        co_await boost::cobalt::left_race(encounterStarted_.wait(), BattleAssetPreparation::warmSharedAssets(ui));
    };
    co_await ui.run(view, warm());
}

} // namespace KysChess
