#include "ChessGuiSessionAdapter.h"
#include "ChessNeigong.h"
#include "ChessEquipment.h"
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
#include "Button.h"
#include "ChessBattleAnalysis.h"
#include "ChessBattleOverview.h"
#include "ChessCatalogQueries.h"
#include "ChessCombo.h"
#include "ChessMagicDefinition.h"
#include "ChessProtagonist.h"
#include "ChessRewardRules.h"
#include "ChessEffectDescription.h"
#include "ChessVfxIds.h"
#include "ChessExpeditionSummary.h"
#include "ChessGameGuide.h"
#include "ChessGuiBattleFlow.h"
#include "ChessManagementRules.h"
#include "ChessMenuFormatting.h"
#include "ChessOfflineBattleScreen.h"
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
#include "ScenePreloader.h"
#include "SubScene.h"
#include "UiGeometry.h"
#include "Talk.h"
#include "TextureManager.h"
#include "UISave.h"
#include "battle/BattlePresentationVisuals.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <format>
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

std::string protagonistBattleFeedback(const ChessGameSession& session, const ChessActionResult& result)
{
    if (session.state().talent != ChessTalentId::Protagonist) return {};
    const auto promoted = std::ranges::find_if(result.events, [&](const ChessSemanticEvent& event) {
        return event.type == ChessSemanticEventType::ChessMerged
            && event.secondaryId == session.content().balance().protagonist().protagonistRoleId;
    });
    if (promoted == result.events.end()) return {};
    const auto* heroPiece = chessProtagonistPiece(session.state());
    assert(heroPiece);
    const auto& hero = *heroPiece->protagonist;
    if (promoted->value == 2)
    {
        std::string text = "小蝦米升至二星！";
        if (hero.normal.comboId >= 0)
            text += std::format("\n普攻羈絆「{}」已生效！", comboDefinition(session.content(), hero.normal.comboId).name);
        else
            text += "\n此後可與兩名本門原生成員出戰「五絕論劍」突破三星。";
        return text;
    }
    if (promoted->value == 3)
    {
        std::string text = "小蝦米突破三星！";
        if (hero.ultimate.comboId >= 0)
            text += std::format("\n絕招羈絆「{}」已生效！", comboDefinition(session.content(), hero.ultimate.comboId).name);
        else if (hero.canToggleSolo(session.content(), heroPiece->star))
            text += "\n保留野球拳，可在整備開啟「獨行」。";
        return text;
    }
    return {};
}

[[nodiscard]] UiTask<void> showBattleCompletionMessage(UiFlow& ui, const ChessGameSession& session, const ChessActionResult& result, std::string message)
{
    const auto lateBloomer = lateBloomerBattleFeedback(session, result);
    const auto protagonist = protagonistBattleFeedback(session, result);
    if (!protagonist.empty()) playChessUpgradeSound();
    if (!lateBloomer.empty()) message += "\n\n" + lateBloomer;
    if (!protagonist.empty()) message += "\n\n" + protagonist;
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
            popupSurface({320, 12, 640, 54});
            popupSurface({250, 500, 780, 195});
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
#ifdef __EMSCRIPTEN__
    // Capture the continuable state, but only publish it for an accepted battle.
    std::optional<ChessSaveSlotData> recovery;
    if (previousPhase == ChessSessionPhase::Management &&
        (action.type == ChessActionType::PrepareBattle || action.type == ChessActionType::StartChallenge))
        recovery.emplace(captureGame(ui));
#endif
    auto result = submitAction(action);
    if (result.accepted)
    {
#ifdef __EMSCRIPTEN__
        if (recovery) Save::writeSlot(Save::RecoverySlot, *recovery);
#endif
        if (preparation_) preparation_->refreshRoster(&action);
        autoSavePostBattleGuiState(ui, session_, previousPhase);
        syncManagementFighterPrefetch();
    }
    return result;
}

void ChessGuiSessionAdapter::clearManagementFighterPrefetch()
{
    managementPrefetch_.reset();
    managementPrefetchedFighterIds_.clear();
}

void ChessGuiSessionAdapter::syncManagementFighterPrefetch()
{
#ifdef __EMSCRIPTEN__
    if (battleEncounterActive_ || session_.state().phase != ChessSessionPhase::Management)
    {
        clearManagementFighterPrefetch();
        return;
    }
    auto fighterIds = chessBattleManagementPrefetchFighterIds(session_.state(), session_.content());
    enemyPrefetch_.appendFighters(fighterIds, session_.state(), session_.content(), session_.random());
    if (fighterIds.empty())
    {
        clearManagementFighterPrefetch();
        return;
    }
    if (managementPrefetch_ && fighterIds == managementPrefetchedFighterIds_)
    {
        return;
    }
    managementPrefetchedFighterIds_ = std::move(fighterIds);
    managementPrefetch_.emplace();
    for (const int fighterId : managementPrefetchedFighterIds_)
    {
        managementPrefetch_->texture(std::format("fight/fight{:03}", fighterId));
    }
#endif
}

UiTask<> ChessGuiSessionAdapter::showBanManagement(UiFlow& ui)
{
    const auto& state = session_.state();
    const bool forced = state.phase == ChessSessionPhase::RewardChoice;
    const auto reward = forced ? state.pendingRewards.front().id : std::string{};
    ChessSelectionPosition position;
    while (!forced || (state.phase == ChessSessionPhase::RewardChoice && state.pendingRewards.front().id == reward))
    {
        bool changeContinuation{};
        auto menu = chessBanSelection(session_);
        menu.chooseSecondary = [&changeContinuation] { changeContinuation = true; };
        if (menu.cards.empty())
        {
            co_await showChessMessage(ui, "尚未遇到可封禁的棋子；商店出現的角色會收錄到封禁清單");
            co_return;
        }
        const int choice = co_await runChessSelection(ui, std::move(menu), &position);
        if (choice < 0 && !forced) co_return;
        ChessAction action{.type = ChessActionType::AddBan, .roleId = choice};
        if (choice < 0) action.type = ChessActionType::SkipForcedBans;
        else if (changeContinuation)
        {
            action.type = ChessActionType::SetContinueShopRole;
            action.value = !state.continuedShopRoleIds.contains(choice);
        }
        else if (!forced && ChessManagementRules::hasCompletedThreeStar(state, choice))
        {
            if (!co_await confirmChessAction(ui, {
                    .title = std::format("永久封禁{}？", session_.content().role(choice)->Name),
                    .accept = "永久封禁", .description = "消耗一個封禁名額，本局無法解除或續刷。", .destructive = true}))
                continue;
        }
        const auto result = submitGuiAction(ui, action);
        if (!result.accepted) co_await showChessMessage(ui, result.description);
    }
}

UiTask<> ChessGuiSessionAdapter::showEquipmentInventory(UiFlow& ui)
{
    ChessSelectionPosition position;
    for (;;)
    {
        bool visitShop{};
        const int selected = co_await runChessSelection(ui, chessEquipmentSelection(session_, visitShop), &position);
        if (visitShop)
        {
            co_await chooseLegendary(ui);
            continue;
        }
        if (selected < 0) co_return;
        if (session_.state().roster.empty())
        {
            co_await showChessMessage(ui, "目前沒有可裝備的棋子");
            continue;
        }

        const bool worn = session_.state().equipmentInventory.at(selected).assignedChessInstanceId >= 0;
        bool unequip{};
        const int target = co_await runChessSelection(ui,
            chessEquipTargetSelection(session_, worn ? &unequip : nullptr));
        if (target < 0 && !unequip) continue;
        const auto result = submitGuiAction(ui, {.type = ChessActionType::Equip,
            .targetChessInstanceId = unequip ? -1 : target, .equipmentInstanceId = selected});
        if (!result.accepted) co_await showChessMessage(ui, result.description);
    }
}

UiTask<> ChessGuiSessionAdapter::chooseLegendary(UiFlow& ui)
{
    legendaryShopVisited_ = true;
    const auto& content = session_.content();
    const int price = content.balance().legendaryShop.price;
    ChessSelectionPosition position;
    for (;;)
    {
        const int id = co_await runChessSelection(ui, chessLegendarySelection(session_), &position);
        if (id < 0) co_return;
        const auto result = submitGuiAction(ui, {.type = ChessActionType::BuyLegendaryEquipment, .itemId = id});
        if (!result.accepted) co_await showChessMessage(ui, result.description);
        else co_await showChessMessage(ui, std::format("花費 {} 金 · 獲得{}", price, chessItemDisplayName(content, id)));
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
        auto card = chessRoleCard(session.content(), state, id);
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
        data.title = "圖鑑";
        co_await runChessSelection(ui, std::move(data), &positions[tab]);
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

    ChessOfflineBattleScreen screen(session_, ui, {
        .swap = [&](int from, int to) -> UiTask<> {
            auto ids = screen.local().formationSlots;
            std::swap(ids[from], ids[to]);
            const auto result = submitGuiAction(ui, {.type = ChessActionType::SetFormation, .chessInstanceIds = std::move(ids)});
            if (!result.accepted) co_await showChessMessage(ui, result.description);
            else screen.setLocal(extractChessPvpComposition(session_), "陣形已更新");
        },
        .exportSave = [&]() -> UiTask<bool> {
            co_return co_await exportPvpCheckpoint(ui, session_);
        },
        .importOpponent = [&]() -> UiTask<std::optional<ChessPvpComposition>> {
            co_return co_await importPvpCheckpoint(ui, session_);
        },
    });

    boost::scope::scope_exit restorePrefetch([this] {
        if (!battleEncounterActive_)
        {
            clearManagementFighterPrefetch();
            syncManagementFighterPrefetch();
        }
    });

    while (co_await ui.run(screen))
    {
        assert(screen.opponent() && ChessManagementRules::formationIsValid(session_.state(), screen.local().formationSlots));
        const auto request = offlinePvpRequest(screen.local(), *screen.opponent(), session_.state().options, screen.seed());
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
        boost::scope::scope_exit restore([this] {
            battleEncounterActive_ = false;
            syncManagementFighterPrefetch();
        });
        ChessGuiSessionAdapter battle(*battleSession, {screen.local().talent, screen.opponent()->talent});
        co_await battle.runPreparedBattle(ui);
        assert(session_.state() == campaignState);
        assert(session_.random().state() == campaignRandom);
        assert(session_.journal().decisions().size() == campaignReplaySize);
        screen.resetSelection();
    }
}

UiTask<bool> ChessGuiSessionAdapter::loadProgress(UiFlow& ui)
{
    UISave slots(UISave::Mode::Load);
    const bool loaded = co_await ui.run(slots);
    resumeReplay_ = slots.tookOver();
    co_return loaded;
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
    const auto& balance = session_.content().balance();
    const int count = session_.state().enemyRerollsThisFight;
    const int cost = balance.enemyRerollCost(count);
    const int nextCost = balance.enemyRerollCost(count + 1);
    if (co_await confirmChessAction(ui, {.title = "逆天改命 · 重抽下場敵軍，地圖可能不變",
        .accept = "確認重抽",
        .description = cost == nextCost
            ? std::format("本次花費 {} 金，已達上限。主線過關後重計。", cost)
            : std::format("本次花費 {} 金，下次 {} 金。主線過關後重計。", cost, nextCost)}))
    {
        ChessAction action;
        action.type = ChessActionType::RerollEnemySeed;
        const auto result = submitGuiAction(ui, action);
        if (!result.accepted)
        {
            co_await showChessMessage(ui, result.description);
        }
        else
        {
            co_await showChessMessage(ui, std::format("花費 {} 金 · 已重抽下場敵軍，地圖可能不變。", cost));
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
    co_await runChessSelection(ui, {.title = "遊戲說明", .cards = std::move(items), .layout = ChessSelectionLayout::Tabbed});
}

UiTask<bool> ChessGuiSessionAdapter::showExpeditionSummary(UiFlow& ui)
{
    const auto lineup = buildChessRewardLineupContext(session_.state(), session_.content());
    co_return co_await showChessExpeditionSummary(ui, session_, lineup, [this, &lineup](UiFlow flow) -> UiTask<> {
        co_await runChessSelection(flow, chessLineupSelection(session_, lineup, 0, false));
    });
}

UiTask<> ChessGuiSessionAdapter::chooseChallenge(UiFlow& ui)
{
    const auto& challenges = session_.content().balance().challenges;
    ChessSelectionPosition position;
    for (;;)
    {
        const auto progress = chessExpeditionProgress(session_.state(), session_.content());
        const int choice = co_await runChessSelection(ui, chessChallengeSelection(session_), &position);
        if (choice < 0) co_return;
        const auto result = submitGuiAction(ui, {.type = ChessActionType::StartChallenge, .challengeName = challenges[choice].name});
        if (!result.accepted)
        {
            co_await showChessMessage(ui, result.error == ChessRuleErrorCode::DeploymentRequired ? "尚未派出棋子" : result.description);
            continue;
        }
        co_await runPreparedBattle(ui);
        if (!progress.allComplete() && chessExpeditionProgress(session_.state(), session_.content()).allComplete())
        {
            if (!(co_await showExpeditionSummary(ui))) co_return;
        }
    }
}

UiTask<> ChessGuiSessionAdapter::chooseReward(UiFlow& ui)
{
    auto [menu, pending, alternate] = chessRewardMenu(session_);
    const bool synergy = pending.kind == ChessRewardKind::Synergy;
    const int choice = co_await runChessSelection(ui, std::move(menu), synergy ? &synergyPosition_ : nullptr);
    if (choice < 0 && alternate.empty()) co_return;
    const auto result = submitGuiAction(ui, {.type = ChessActionType::ChooseReward,
        .rewardId = choice < 0 ? alternate : pending.options[choice].id});
    if (!result.accepted) co_await showChessMessage(ui, result.description);
    else if (choice >= 0)
    {
        const auto& reward = pending.options[choice];
        const auto message = chessRewardFeedback(session_.content(), reward, result);
        if (!message.empty()) co_await showChessMessage(ui, message);
        if (reward.kind == ChessRewardKind::Piece && std::ranges::contains(result.events,
            ChessSemanticEventType::ChessMerged, &ChessSemanticEvent::type)) playChessUpgradeSound();
    }
}

UiTask<std::string> ChessGuiSessionAdapter::chooseProtagonistLesson(UiFlow& ui, int focusTeacherInstanceId)
{
    const auto& state = session_.state();
    const auto& content = session_.content();
    const auto& piece = *chessProtagonistPiece(state);
    const auto& hero = *piece.protagonist;
    const auto choices = chessProtagonistChoices(state, content);
    const bool bothOpen = hero.normal.teacherRoleId < 0 && hero.ultimate.teacherRoleId < 0;
    bool ultimate = hero.normal.teacherRoleId >= 0;
    ChessSelectionPosition position;
    for (;;)
    {
        auto menu = chessProtagonistLessonSelection(session_, choices, ultimate, focusTeacherInstanceId);
        bool switchSlot{};
        if (bothOpen)
        {
            menu.title = "拜師學藝";
            const auto change = [&] { switchSlot = true; };
            menu.headerTabs.push_back({"普攻", change, !ultimate, ChessUiStyle::Icon::LightStrike});
            menu.headerTabs.push_back({"絕招", change, ultimate, ChessUiStyle::Icon::Ultimate});
        }
        auto lessonFacts = menu.headerFacts;
        const int picked = co_await runChessSelection(ui, std::move(menu), &position);
        if (switchSlot)
        {
            ultimate = !ultimate;
            continue;
        }
        if (picked < 0) co_return std::string{};

        const auto& choice = choices[picked];
        const auto& teacher = state.roster.at(choice.teacherInstanceId);
        const auto& teacherName = content.role(teacher.roleId)->Name;
        const auto& move = content.magic(choice.magicId)->Name;
        const auto* slot = ultimate ? "絕招" : "普攻";
        lessonFacts.push_back({"傳承羈絆", choice.comboId < 0 ? "無新羈絆"
            : std::format("{}（{}）", comboDefinition(content, choice.comboId).name, chessLessonTiming(piece.star, ultimate)),
            ChessUiStyle::context});

        const bool losesSolo = ultimate && hero.soloEnabled() && choice.comboId != hero.ultimate.comboId;
        if (!co_await confirmChessAction(ui, {
                .title = std::format("向{}學習{}「{}」？", teacherName, slot, move),
                .accept = "確認拜師",
                .cancel = "再想想",
                .description = std::format("{}\n{}只可學一次，確認後無法更改。", losesSolo
                    ? "換掉野球拳並退出獨行。改用新絕招的武功特效與開場內力。"
                    : ultimate
                    ? "改用新絕招的武功特效與開場內力。小蝦米的勝場屬性成長仍加倍。"
                    : "普攻只繼承師父的攻擊形態、射程與彈速。", slot),
                .facts = std::move(lessonFacts),
            }))
            continue;
        const auto result = submitGuiAction(ui, {.type = ChessActionType::ChooseReward, .rewardId = choice.id});
        if (!result.accepted)
        {
            co_await showChessMessage(ui, result.description);
            co_return std::string{};
        }
        playChessUpgradeSound();
        co_return move;
    }
}

UiTask<void> ChessGuiSessionAdapter::chooseMap(UiFlow& ui, const ChessLegalActionDescriptor& descriptor)
{
    const int choice = co_await runChessSelection(ui, chessMapSelection(session_.content(), descriptor.candidateIds));
    assert(choice >= 0);
    const auto result = submitGuiAction(ui, {.type = ChessActionType::ChooseMap, .mapId = choice});
    if (!result.accepted) co_await showChessMessage(ui, result.description);
}

UiTask<void> ChessGuiSessionAdapter::runPreparedBattle(UiFlow& ui)
{
    battleEncounterActive_ = true;
    encounterStarted_.notify();
    clearManagementFighterPrefetch();
    boost::scope::scope_exit restoreManagementPrefetch([this]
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
            const auto context = chessBattleReportContext(prepared, battleFight);
            BattleStatsView stats(
                battle.makePostBattleSummary(), session_.presentationBattleReport(), session_.content(), prepared, talents,
                std::format("{} · {} · {}", context, chessDifficultyDisplayName(session_.content().difficulty()),
                    chessBattleMapDisplayName(session_.content(), prepared.chosenMapId)),
                ChessPostBattleTipContext::fromState(session_.state()));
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
                std::string message = prepared.kind == PreparedChessBattleKind::Challenge
                    ? "挑戰失敗！請調整陣容後再試"
                    : "戰鬥失敗！請調整陣容後再試";
                if (prepared.kind == PreparedChessBattleKind::Campaign && !session_.state().campaignComplete)
                {
                    const auto& challenges = session_.content().balance().challenges;
                    const std::size_t earlyCount = std::min<std::size_t>(5, challenges.size());
                    const bool hasEarlyChallenge = std::any_of(challenges.begin(), challenges.begin() + earlyCount,
                        [&](const auto& ch) { return !session_.state().completedChallengeNames.contains(ch.name); });
                    if (hasEarlyChallenge)
                    {
                        message += "\n\n提示：卡關時可先挑戰「遠征挑戰」中的早期關卡，首勝可領取金幣、內功、升星或裝備以強化陣容。";
                    }
                }
                co_await showBattleCompletionMessage(ui, session_, actionResult, message);
            }
            continue;
        }
        if (prepared.kind == PreparedChessBattleKind::Challenge)
        {
            if (session_.state().talent == ChessTalentId::Protagonist
                && prepared.stableBattleId == ChessProtagonist::challenge)
            {
                if (!protagonistBattleFeedback(session_, actionResult).empty())
                {
                    co_await showBattleCompletionMessage(ui, session_, actionResult, "五絕論劍勝利！");
                }
                else
                {
                    const auto* heroPiece = chessProtagonistPiece(session_.state());
                    assert(heroPiece);
                    std::string message;
                    if (heroPiece->star >= 3)
                        message = "挑戰勝利！（小蝦米已突破三星）";
                    else if (heroPiece->star < 2)
                        message = "挑戰勝利！\n\n小蝦米須先通過第 3 關升至二星，再攜兩名不同本門原生成員出戰五絕論劍，方可突破三星（日後可重挑）。";
                    else if (heroPiece->protagonist->disciplineId < 0)
                        message = "挑戰勝利！\n\n小蝦米尚未選定本門。於整備選定本門並攜兩名不同本門原生成員出戰五絕論劍，即可突破三星（日後可重挑）。";
                    else
                    {
                        const auto& disc = comboDefinition(session_.content(), heroPiece->protagonist->disciplineId).name;
                        const auto companions = chessProtagonistCompanionRoleIds(session_.state(), session_.content()).size();
                        message = std::format(
                            "挑戰勝利！\n\n本場「{}」原生成員不足 2 名（目前 {}/2）。補齊兩名不同原生成員後可重挑五絕論劍突破三星。",
                            disc, companions);
                    }
                    co_await showBattleCompletionMessage(ui, session_, actionResult, std::move(message));
                }
                continue;
            }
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
        if (session_.state().fight == legendaryShop.unlockFight)
        {
            const auto message = std::format(
                "神兵商店已開放\n\n少俠已闖過第{}關。在整備畫面點選「商店」旁的「神兵商店」，即可選購傳說裝備，每件{}金。",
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
    do
    {
        resumeReplay_ = false;
        if (session_.state().phase == ChessSessionPhase::BattlePreparation)
            co_await runPreparedBattle(ui);
        co_await showManagement(ui);
        if (resumeReplay_) preparation_.reset();
    } while (resumeReplay_);
}

UiTask<void> ChessGuiSessionAdapter::showManagement(UiFlow& ui)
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
