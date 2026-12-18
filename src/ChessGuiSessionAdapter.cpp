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
#include <cstdint>
#include <ctime>
#include <format>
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
        if (preparation_) preparation_->refreshRoster(&action);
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
    enemyPrefetch_.appendHeads(headIds, session_.state(), session_.content(), session_.random());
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
    ChessSelectionPosition position;
    while (!forced || (state.phase == ChessSessionPhase::RewardChoice && state.pendingRewards.front().id == reward))
    {
        auto menu = chessBanSelection(session_);
        if (menu.cards.empty())
        {
            co_await showChessMessage(ui, "尚未遇到可封禁的棋子；商店出現的角色會收錄到封禁清單");
            co_return;
        }
        const int choice = co_await runChessSelection(ui, std::move(menu), &position);
        if (choice < 0 && !forced) co_return;
        const auto result = submitGuiAction(ui, choice < 0 ? ChessAction{.type = ChessActionType::SkipForcedBans}
            : ChessAction{.type = ChessActionType::AddBan, .roleId = choice});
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

        const int target = co_await runChessSelection(ui, chessEquipTargetSelection(session_));
        if (target < 0) continue;
        const auto result = submitGuiAction(ui, {.type = ChessActionType::Equip,
            .targetChessInstanceId = target, .equipmentInstanceId = selected});
        if (!result.accepted) co_await showChessMessage(ui, result.description);
    }
}

UiTask<> ChessGuiSessionAdapter::chooseLegendary(UiFlow& ui)
{
    const auto& content = session_.content();
    const int price = content.balance().legendaryShop.price;
    ChessSelectionPosition position;
    for (;;)
    {
        const int id = co_await runChessSelection(ui, chessLegendarySelection(session_), &position);
        if (id < 0) co_return;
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
