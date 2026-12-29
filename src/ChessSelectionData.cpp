#include "ChessSelectionData.h"
#include "ChessMagicDefinition.h"
#include "ChessMenuFormatting.h"
#include "ChessGameQueries.h"
#include "ChessProtagonist.h"
#include "ChessRewardRules.h"

#include <algorithm>
#include <cassert>
#include <format>
#include <map>
#include <memory>
#include <tuple>
#include <utility>

namespace KysChess
{
ChessSelectionItem chessRoleCard(const ChessGameContent& content, const ChessSessionState& state,
    int roleId, int star, int instanceId, ChessCharacterContext context)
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
    item.comboSource = {&content, &state};
    return item;
}

namespace
{
ChessSelectionItem equipmentCard(const ChessGameSession& session, const EquipmentDef& equipment, int instanceId = -1)
{
    const auto metadata = chessEquipmentMetadata(session.content(), equipment.itemId, EffectDescriptionStyle::Full);
    return {
        .title = metadata.name,
        .subtitle = chessEquipmentTypeName(equipment.equipType),
        .badge = chessRewardTierLabel(equipment.tier),
        .image = {"item", session.content().itemIconId(equipment.itemId)},
        .accent = chessRewardTierColor(equipment.tier),
        .category = chessEquipmentTypeName(equipment.equipType),
        .effectRows = panelTextRowsForEquipment(session.content(), metadata, std::nullopt, session.state().backboneConvertedRoleId),
        .key = instanceId < 0 ? std::format("item:{}", equipment.itemId) : std::format("equipment:{}", instanceId),
    };
}
} // namespace

ChessSelection chessEquipmentSelection(const ChessGameSession& session, bool& visitShop)
{
    ChessSelection data{.title = "裝備一覽"};
    for (const auto& row : chessEquipmentRows(session.state(), session.content()))
    {
        auto& card = data.cards.emplace_back(equipmentCard(session, *row.definition, row.instanceId()));
        card.subtitle = !row.instance ? "未持有" : row.instance->assignedChessInstanceId >= 0 ? "已裝備" : "行囊";
        card.actionEnabled = row.instance != nullptr;
        card.choiceId = row.instanceId();
    }
    if (ChessManagementRules::legendaryShopUnlocked(session.state(), session.content()))
        data.headerTabs.push_back({.label = std::format("神兵商店 {} 金", session.content().balance().legendaryShop.price),
            .choose = [&visitShop] { visitShop = true; }, .icon = ChessUiStyle::Icon::Sword});
    return data;
}

ChessSelection chessLegendarySelection(const ChessGameSession& session)
{
    const int money = session.state().money;
    const int price = session.content().balance().legendaryShop.price;
    ChessSelection data{.title = std::format("神兵商店　持有 {} 金", money), .shopMode = true};
    for (const auto& gear : session.content().equipment())
    {
        if (gear.tier != 4) continue;
        auto& card = data.cards.emplace_back(equipmentCard(session, gear));
        card.subtitle = std::format("{} 金", price);
        card.actionEnabled = money >= price;
        card.actionLabel = card.actionEnabled ? "購買" : chessGoldShortfall(price, money);
        card.choiceId = gear.itemId;
    }
    return data;
}

ChessSelection chessEquipTargetSelection(const ChessGameSession& session, bool* unequip)
{
    ChessSelection data{.title = "選擇棋子", .actionLabel = "裝備"};
    for (const auto& [id, piece] : session.state().roster)
        data.cards.emplace_back(chessRoleCard(session.content(), session.state(), piece.roleId, piece.star, id)).choiceId = id;
    if (unequip)
        data.headerTabs.push_back({.label = "卸回行囊",
            .choose = [unequip] { *unequip = true; }, .icon = ChessUiStyle::Icon::Bag});
    return data;
}

ChessSelectionItem chessNeigongCard(const NeigongDef& neigong)
{
    ChessSelectionItem card{
        .title = neigong.name,
        .badge = chessRewardTierLabel(neigong.tier),
        .image = {"chess-magic-icons", neigong.iconId},
        .accent = chessRewardTierColor(neigong.tier),
        .category = chessRewardTierLabel(neigong.tier),
    };
    card.effectRows = panelTextRowsForEffectDescription(describeGameplayEffects(neigong.effects, EffectDescriptionStyle::Full));
    for (auto& row : card.effectRows) row.tone = PanelTextTone::Effect;
    return card;
}

ChessCharacterPresentation chessLineupCharacter(const ChessGameSession& session, int instanceId)
{
    const auto& piece = session.state().roster.at(instanceId);
    return buildChessCharacterPresentation(session.content(), session.state(),
        piece.roleId, piece.star, piece.instanceId, ChessCharacterContext::Owned);
}

ChessSelection chessLineupSelection(const ChessGameSession& session, const ChessRewardLineupContext& summary,
    int initialTab, bool includeBench)
{
    const auto& state = session.state();
    const auto& content = session.content();
    const ChessComboBrowseData comboSource{&content, &state};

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
                .inspect = [&session, id = unit.instanceId] { return chessLineupCharacter(session, id); },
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
            .cells = ChessOverviewCells{.image = {"chess-magic-icons", neigong.iconId},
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
                .cells = ChessOverviewCells{.image = {"item", content.itemIconId(eq.itemId)},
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

    return {.title = "目前陣容", .cards = std::move(tabs), .layout = ChessSelectionLayout::Tabbed, .initialItem = initialTab};
}

namespace
{
ChessSelectionLineupPanel lineupPanel(const ChessGameSession& session, int tab)
{
    return {buildChessRewardLineupContext(session.state(), session.content()), tab, &session};
}

ChessPendingReward managementSynergyChoice(const ChessGameSession& session)
{
    const auto& state = session.state();
    if (state.talent == ChessTalentId::Alliance)
        return ChessRewardRules::talentComboChoice(session.content());

    assert(state.talent == ChessTalentId::Protagonist);
    ChessPendingReward pending{.kind = ChessRewardKind::Synergy};
    for (const auto& choice : chessProtagonistChoices(state, session.content()))
        if (choice.teacherInstanceId < 0 && !choice.isSoloToggle())
            pending.options.push_back({choice.id, pending.kind, choice.comboId});
    return pending;
}

ChessSelectionItem comboCard(const ChessGameSession& session, const ComboDef& combo)
{
    auto progress = evaluateChessComboProgress(session.state(), session.content(), combo);
    ChessSelectionItem card{
        .title = combo.name,
        .subtitle = progress.active ? "已啟動" : "",
        .badge = formatChessComboProgressCount(progress),
        .image = {"chess-synergies", combo.iconId},
        .accent = progress.active ? ChessUiStyle::positive : ChessUiStyle::muted,
        .category = progress.active ? "已啟動" : "未啟動",
        .comboSource = {&session.content(), &session.state()},
        .comboId = combo.id,
    };
    // Keep the badge and filters on the live lineup. Show the resulting tier in the inspector.
    const bool discipline = session.state().talent == ChessTalentId::Protagonist;
    if (discipline)
    {
        auto projected = session.state();
        const int heroId = chessProtagonistPiece(projected)->instanceId;
        projected.roster.at(heroId).protagonist->disciplineId = combo.id;
        progress = evaluateChessComboProgress(projected, session.content(), combo);
    }
    const int threshold = progress.activeThresholdIndex >= 0 ? progress.activeThresholdIndex : 0;
    if (!combo.thresholds.empty())
    {
        const auto& tier = combo.thresholds[threshold];
        card.facts = {{discipline ? "選定後" : "人數", std::format("{} / {}", progress.effectiveCount, progress.displayTargetCount)},
            {"階段", tier.name}};
        card.summary = joinEffectDescriptionRows(describeGameplayEffectsAndManagementRules(
            tier.effects, tier.managementRules, EffectDescriptionStyle::Compact), " · ");
    }
    for (const int id : combo.memberRoleIds)
        if (const auto* role = session.content().role(id)) card.memberHeads.push_back(role->HeadID);
    return card;
}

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
        return {.title = chessItemDisplayName(content, value), .image = {"item", content.itemIconId(value)}, .summary = option.id};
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
    case InternalSkill: return chessNeigongCard(neigongDefinition(content, id));
    case Piece: return chessRoleCard(content, state, id, 1, -1, ChessCharacterContext::RunPool);
    case BackboneConversion: return chessRoleCard(content, state, id, 1, -1, ChessCharacterContext::BackboneOpening);
    case Synergy: return comboCard(session, comboDefinition(content, id));
    case StarUpgrade:
    {
        const auto& piece = state.roster.at(id);
        return chessRoleCard(content, state, piece.roleId, option.value2, piece.instanceId);
    }
    case ChallengeReward: return challengeRewardCard(content, option);
    case ForcedBan: std::unreachable();
    }
    std::unreachable();
}

} // namespace

ChessRewardMenu chessRewardMenu(const ChessGameSession& session)
{
    using enum ChessRewardKind;
    const auto& state = session.state();
    const auto& content = session.content();
    const bool reopening = state.phase == ChessSessionPhase::Management;
    auto pending = reopening ? managementSynergyChoice(session) : state.pendingRewards.front();
    auto& options = pending.options;
    std::optional<int> hiddenPrice;
    if (!reopening)
        std::erase_if(options, [&](const auto& option) {
            const auto error = session.validateAction({.type = ChessActionType::ChooseReward, .rewardId = option.id});
            if (error == ChessRuleErrorCode::InsufficientGold && (!hiddenPrice || option.goldCost < *hiddenPrice))
                hiddenPrice = option.goldCost;
            return error != ChessRuleErrorCode::None;
        });

    const bool paidOptions = std::ranges::any_of(options, [](const auto& option) { return option.goldCost > 0; });
    ChessSelection data{.actionLabel = "領取", .headerNote = std::format("持有 {} 金", state.money), .backLabel = {}};
    std::string alternate;
    switch (pending.kind)
    {
    case BackboneConversion:
    {
        data.title = "中堅 · 選擇轉換棋子";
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
        if (state.talent == ChessTalentId::Protagonist)
        {
            data.title = "選定本門";
            data.headerNote = "小蝦米永久加入所選羈絆。五絕論劍需兩名不同的本門原生成員出戰";
            data.actionLabel = "確認選定";
        }
        else
        {
            data.title = "合縱 · 選擇加點羈絆";
            data.headerNote = "選定後本局永久生效 · 稍後可從整備上方的「合縱」選擇";
            data.actionLabel = "確認加點";
            if (!reopening) alternate = ChessRewardRules::deferSynergy;
        }
        data.backLabel = "稍後選擇";
        break;
    case Equipment:
        data.title = "選擇裝備獎勵";
        data.layout = ChessSelectionLayout::ItemReward;
        std::ranges::stable_sort(options, {}, [&](const auto& option) {
            const auto& gear = *equipmentDefinition(content, option.value);
            return std::tuple{option.goldCost, gear.tier, gear.equipType};
        });
        break;
    case InternalSkill:
        data.title = "選擇一門內功";
        data.headerNote = paidOptions || hiddenPrice ? "習得後全隊生效 · " + data.headerNote : "免費習得，全隊生效";
        data.layout = ChessSelectionLayout::Neigong;
        std::ranges::stable_sort(options, {}, [&](const auto& option) {
            return std::pair{option.goldCost, neigongDefinition(content, option.value).tier};
        });
        break;
    case Piece: data.title = "選擇棋子"; break;
    case StarUpgrade: data.title = chessStarUpgradeRewardTitle(state, pending); break;
    case ChallengeReward:
        data.title = "選擇獎勵";
        if (options.size() <= 3) data.layout = ChessSelectionLayout::ShortChoice;
        break;
    case ForcedBan: std::unreachable();
    }
    if (!state.roster.empty())
    {
        const int tab = pending.kind == Equipment || pending.kind == InternalSkill ? 2 : pending.kind == Synergy ? 1 : 0;
        data.lineup = lineupPanel(session, tab);
    }
    if (hiddenPrice)
        data.headerNote += " · 解鎖額外候選" + chessGoldShortfall(*hiddenPrice, state.money);
    else if (paidOptions && pending.kind != InternalSkill)
        data.headerNote += " · 額外候選需付費";
    for (const auto& option : options)
    {
        auto& card = data.cards.emplace_back(rewardCard(session, option));
        card.key = option.id;
        if (pending.kind == BackboneConversion || pending.kind == Synergy) continue;
        card.actionLabel = option.goldCost > 0 ? std::format("支付 {} 金", option.goldCost) : "免費領取";
        if (pending.kind == InternalSkill && !paidOptions && !hiddenPrice) continue;
        if (!card.subtitle.empty()) card.subtitle += " · ";
        if (pending.kind == InternalSkill && option.goldCost > 0)
        {
            card.subtitle += std::format("{} 金", option.goldCost);
            card.subtitleColor = ChessUiStyle::gold;
        }
        else card.subtitle += option.goldCost > 0 ? std::format("額外候選 {} 金", option.goldCost) : "免費";
    }
    return {std::move(data), std::move(pending), std::move(alternate)};
}

std::string chessRewardFeedback(const ChessGameContent& content, const ChessRewardOption& reward, const ChessActionResult& result)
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

ChessSelection chessBanSelection(const ChessGameSession& session)
{
    const auto& state = session.state();
    const bool forced = state.phase == ChessSessionPhase::RewardChoice;
    const int maximum = ChessManagementRules::maximumBanCount(state, session.content());
    const int used = int(state.bannedRoleIds.size());
    const int remaining = forced ? state.pendingRewards.front().parameter : std::max(0, maximum - used);
    ChessSelection data{.title = forced ? "禁棋選擇" : "封禁管理", .actionLabel = "封禁", .doubleClickConfirms = true};
    if (forced)
    {
        const auto& pending = state.pendingRewards.front();
        data.headerNote = std::format("≤{}費 · 剩餘 {}/{}", pending.eligibleTiers.front(), remaining, pending.choiceCount);
        if (!state.roster.empty()) data.lineup = lineupPanel(session, 0);
        data.backLabel = "放棄剩餘";
        data.backConfirmation = ChessConfirmation{.title = "放棄本次禁棋機會？",
            .accept = std::format("確認放棄剩餘{}次（不會保留）", remaining), .cancel = "繼續選擇", .destructive = true};
    }
    else data.headerNote = std::format("已禁 {}/{} · 剩餘 {}", used, maximum, remaining);
    if (!remaining) data.headerNote += " · 封禁名額已滿";
    else data.headerNote += forced ? " · 雙擊或點封禁永久禁用" : " · 雙擊未滿星棋子可永久封禁";
    int excluded{};
    auto add = [&](int id) {
        const int star = forced ? 1 : std::max(1, queryChessRoleCopies(state, id).highestStar);
        auto& card = data.cards.emplace_back(chessRoleCard(session.content(), state, id, star, -1, ChessCharacterContext::RunPool));
        card.choiceId = id;
        card.actionEnabled = session.validateAction({.type = ChessActionType::AddBan, .roleId = id}) == ChessRuleErrorCode::None;
        if (card.character->banned) card.subtitle = "已封禁 · 本局永久";
        else if (!forced && star >= 3)
        {
            const bool continued = state.continuedShopRoleIds.contains(id);
            if (!continued) ++excluded;
            card.subtitle = continued ? "滿星續刷" : "滿星不刷";
            card.subtitleColor = continued ? ChessUiStyle::context : ChessUiStyle::muted;
            card.secondaryActionLabel = continued ? "停止刷新" : "繼續刷新";
            card.actionLabel = !state.seenRoleIds.contains(id) ? "商店未見" : remaining ? "永久封禁" : "名額已滿";
        }
        else card.subtitle = remaining ? "可封禁" : "封禁名額已滿";
        card.character->context = card.subtitle;
    };
    if (forced)
        for (const auto& option : state.pendingRewards.front().options) add(option.value);
    else
    {
        for (int role : chessBanManagementRoleIds(state, session.content())) add(role);
        data.headerNote += std::format(" · 滿星不刷 {} · 滿星續刷 {}", excluded, state.continuedShopRoleIds.size());
    }
    return data;
}

namespace
{
// Build only the opened challenge. Its inspection callbacks own the analysis used by the nested synergy view.
void challengeOverview(ChessSelectionItem& card, const ChessGameContent& content,
    const BalanceConfig::ChallengeDef& challenge, bool complete, const ChessSessionPiece* hero,
    std::span<const int> companions)
{
    using namespace ChessUiStyle;
    auto battle = std::make_shared<const ChessPreparedBattleAnalysis>(analyzeChessChallengeEnemies(content, challenge));
    card.comboSource = {.content = &content, .combos = battle->enemySynergies, .units = battle->units, .team = 1, .title = "敵方羈絆"};
    auto& enemies = card.overview.emplace_back(540);
    auto& heading = enemies.rows.emplace_back(std::format("{} 人", battle->units.size()), context, true);
    auto& badges = heading.synergies.emplace();
    for (const auto& synergy : battle->enemySynergies)
        badges.push_back(chessCharacterSynergyEntry(comboDefinition(content, synergy.comboId), synergy));
    for (const auto& unit : battle->units)
    {
        auto& enemy = enemies.rows.emplace_back();
        enemy.detail.appendPiece(unit.name, unit.tier);
        enemy.detail.text += " " + chessStars(unit.star);
        if (unit.weaponItemId >= 0) enemy.detail.text += " · " + unit.weaponName;
        if (unit.armorItemId >= 0) enemy.detail.text += " · " + unit.armorName;
        enemy.inspect = [&content, battle, &unit] {
            return buildChessBattleCharacterPresentation(content, unit, battle->enemySynergies);
        };
    }
    auto& rewards = card.overview.emplace_back(380).rows;
    if (hero)
    {
        const int discipline = hero->protagonist->disciplineId;
        rewards.emplace_back("突破獎勵", gold, true);
        if (hero->star == 3)
        {
            rewards.emplace_back("小蝦米 ★★★ · 已突破", positive);
            return;
        }
        rewards.emplace_back("小蝦米 ★★ → ★★★", ink);
        const bool twoStars = hero->star == 2;
        rewards.emplace_back(twoStars ? "✓ 小蝦米二星" : "通過第 3 關升至二星", twoStars ? positive : muted);
        if (discipline < 0)
            rewards.emplace_back("先於整備選定本門", gold);
        else
        {
            const bool ready = companions.size() >= 2;
            rewards.emplace_back(std::format("{}{}同門出戰 {}/2", ready ? "✓ " : "",
                comboDefinition(content, discipline).name, companions.size()), ready ? positive : gold);
            if (!companions.empty())
                rewards.push_back({.detail = chessPieceNames(content, companions, -1)});
        }
        if (companions.size() < 2)
            rewards.emplace_back("需兩名不同的本門原生成員", muted);
        return;
    }
    rewards.emplace_back(complete ? "首勝獎勵 · 已領取" : challenge.rewards.size() > 1 ? "首勝獎勵 · 擇一" : "首勝獎勵",
        complete ? muted : gold, true);
    for (const auto& reward : challenge.rewards)
        rewards.emplace_back(std::format("{}. {}", rewards.size(), chessChallengeRewardDescription(content, reward)), complete ? muted : ink);
}

ChessCharacterPresentation previewLesson(ChessSessionState& projected, const ChessGameContent& content, const std::string& id)
{
    std::vector<ChessSemanticEvent> events;
    applyChessProtagonistChoice(projected, content, id, events);
    const auto& piece = *chessProtagonistPiece(projected);
    auto character = buildChessCharacterPresentation(
        content, projected, piece.roleId, piece.star, piece.instanceId, ChessCharacterContext::Owned);
    character.context = "拜師後預覽";
    return character;
}
} // namespace

ChessSelection chessProtagonistLessonSelection(
    const ChessGameSession& session, std::span<const ChessProtagonistChoice> choices,
    bool ultimate, int focusTeacherInstanceId)
{
    const auto& content = session.content();
    const auto& state = session.state();
    const auto& hero = *chessProtagonistPiece(state);
    const auto& role = *content.role(hero.roleId);
    const auto slots = content.roleCastSlots(role, hero.star, role.Cost, &*hero.protagonist);
    const auto& [replaced, power] = ultimate ? slots->ultimate : slots->normal;
    const auto* retained = (ultimate ? slots->normal : slots->ultimate).first;
    const auto timing = chessLessonTiming(hero.star, ultimate);
    ChessSelection data{
        .title = ultimate ? "拜師學絕招" : "拜師學普攻",
        .headerFacts = {
            {ultimate ? "替換絕招" : "替換普攻", replaced->Name, ChessUiStyle::negative},
            {ultimate ? "保留普攻" : "保留絕招", retained->Name, ChessUiStyle::positive},
            {"沿用自身威力", std::to_string(power), ChessUiStyle::gold},
        },
        .backLabel = "稍後決定",
        .previewLabel = "預覽小蝦米",
        .inspectionBackLabel = "返回師父",
    };
    if (!ultimate)
        data.headerFacts.push_back({"普攻規則", "無武功特效"});
    else if (const auto bonus = chessWinDamageBonus(content, replaced->ID, std::max(1, hero.fightsWon)))
        data.headerFacts.push_back({"失去勝場加傷", hero.fightsWon == 0
            ? std::format("每勝追加 {} 點", *bonus) : std::format("每次主擊 {} 點", *bonus), ChessUiStyle::negative});
    std::map<int, int> teachers;
    for (int i = 0; i < int(choices.size()); ++i)
    {
        const auto& choice = choices[i];
        const int id = choice.teacherInstanceId;
        if (id < 0 || choice.ultimate != ultimate) continue;
        const auto [it, added] = teachers.try_emplace(id, int(data.cards.size()));
        if (added)
        {
            const auto& teacher = state.roster.at(id);
            auto& card = data.cards.emplace_back(chessRoleCard(
                content, state, teacher.roleId, teacher.star, id, ChessCharacterContext::Owned));
            if (id == focusTeacherInstanceId) data.initialItem = it->second;
            card.category.clear();
            card.subtitle = content.magic(choice.magicId)->Name;
            card.actionLabel = "學習" + card.subtitle;
            card.choiceId = i;
            card.optionLabel = choice.comboId < 0 ? "只學招式" : "羈絆擇一";
            if (choice.comboId >= 0) card.optionNote = timing;
        }
        auto& card = data.cards[it->second];
        const auto& synergies = card.character->synergies;
        const auto entry = std::ranges::find(synergies, choice.comboId, &ChessCharacterEntry::id);
        assert(choice.comboId < 0 || entry != synergies.end());
        card.options.push_back({
            .key = choice.comboId,
            .choiceId = i,
            .label = choice.comboId < 0 ? "無新羈絆" : entry->title,
            .tooltip = choice.comboId < 0 ? "只學習招式" : entry->tooltip,
            .project = [&content, key = choice.id](ChessSessionState& projected) {
                return previewLesson(projected, content, key);
            },
        });
    }
    return data;
}

ChessSelection chessRecordedLessonSelection(const ChessGameSession& session, std::string_view rewardId)
{
    const auto choices = chessProtagonistChoices(session.state(), session.content());
    auto menu = chessProtagonistLessonSelection(session, choices, rewardId.starts_with("learn:ultimate:"));
    for (auto& card : menu.cards)
    {
        for (const auto& option : card.options)
        {
            if (choices[option.choiceId].id != rewardId) continue;
            card.key = rewardId;
            card.subtitle += std::format("（{}）", option.label);
            card.choiceId = option.choiceId;
            break;
        }
    }
    return menu;
}

ChessSelection chessChallengeSelection(const ChessGameSession& session)
{
    using namespace ChessUiStyle;
    const auto& content = session.content();
    const auto& state = session.state();
    const auto progress = chessExpeditionProgress(state, content);
    ChessSelection data{.title = std::format("遠征挑戰　已完成 {}/{}", progress.completed, progress.total),
        .layout = ChessSelectionLayout::Overview, .actionLabel = "挑戰",
        .headerNote = "不推進主線、戰敗無懲罰 · 僅首勝領獎與累計勝場 · 遇阻可先破早期遠征"};
    const auto* heroPiece = chessProtagonistPiece(state);
    if (heroPiece) data.headerNote = "不推進主線、戰敗無懲罰 · 僅首勝累計勝場 · 遇阻可先破早期遠征 · 五絕論劍可重挑突破";
    for (const auto& challenge : content.balance().challenges)
    {
        const bool complete = state.completedChallengeNames.contains(challenge.name);
        const auto* trialHero = challenge.name == ChessProtagonist::challenge ? heroPiece : nullptr;
        std::vector<int> companions;
        auto& card = data.cards.emplace_back();
        card.title = card.key = challenge.name;
        card.subtitle = challenge.description;
        card.badge = complete ? "已完成" : "待挑戰";
        card.image = challenge.enemies.empty() ? chessSelectionIcon(Icon::Mountain)
            : ChessSelectionImage{"head", content.role(challenge.enemies.front().roleId)->HeadID};
        if (trialHero)
        {
            if (trialHero->star == 3)
            {
                card.badge = "已突破";
                card.accent = positive;
                card.badgeIcon = Icon::Victory;
                card.actionLabel = "再戰 · 已突破三星";
            }
            else
            {
                companions = chessProtagonistCompanionRoleIds(state, content);
                const bool ready = trialHero->star == 2 && companions.size() >= 2;
                card.badge = complete ? "可重挑" : ready ? "可突破" : "待突破";
                card.accent = complete || ready ? gold : context;
                card.actionLabel = complete ? "重挑" : "挑戰";
                if (ready) card.actionLabel += " · 突破三星";
            }
        }
        else if (complete)
        {
            card.accent = positive;
            card.badgeIcon = Icon::Victory;
            card.actionLabel = "再戰 · 無首勝獎勵";
        }
        card.loadOverview = [&content, &challenge, complete, trialHero, companions = std::move(companions)](ChessSelectionItem& item) {
            challengeOverview(item, content, challenge, complete, trialHero, companions);
        };
    }
    return data;
}
} // namespace KysChess
