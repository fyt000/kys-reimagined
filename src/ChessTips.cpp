#include "ChessTips.h"

#include "ChessCombo.h"
#include "ChessManagementRules.h"
#include "ChessMenuFormatting.h"
#include "ChessNeigong.h"
#include "ChessProgressionRules.h"

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <utility>

namespace KysChess
{
namespace
{

struct CapacitySynergyInfo
{
    std::string name;
    int threshold{};
};

std::optional<CapacitySynergyInfo> findDeploymentCapacitySynergy(const ChessGameContent& content)
{
    for (const auto& combo : content.combos())
    {
        if (combo.isNpcOnly) continue;
        for (const auto& tier : combo.thresholds)
        {
            const bool grantsCapacity = std::ranges::any_of(tier.managementRules, [](const auto& rule) {
                return std::holds_alternative<DeploymentCapacityRule>(rule);
            });
            if (grantsCapacity) return CapacitySynergyInfo{combo.name, tier.count};
        }
    }
    return std::nullopt;
}

bool bansAvailable(const ChessGameContent& content, ChessTalentId talentId)
{
    const auto& balance = content.balance();
    return balance.banBaseCount > 0 || balance.banCountPerLevel > 0
        || !balance.banUnlocks.empty() || balance.talent(talentId).openingBans > 0;
}

bool hasWinGrowth(const BalanceConfig& balance)
{
    return balance.fightWinGrowthHP > 0 || balance.fightWinGrowthAtk > 0 || balance.fightWinGrowthDef > 0
        || balance.fightWinGrowthWeapon > 0 || balance.fightWinGrowthSpeed > 0;
}

bool hasPaidExtraRewards(const ChessGameContent& content, ChessTalentId talentId)
{
    if (content.neigongConfig().additionalOptionCost > 0) return true;
    const auto& balance = content.balance();
    const auto anyPaid = [](const std::vector<BalanceConfig::PlayerEquipmentReward>& rewards) {
        return std::ranges::any_of(rewards, [](const auto& reward) { return reward.additionalOptionCost > 0; });
    };
    if (anyPaid(balance.playerEquipmentRewards)) return true;
    const auto it = balance.talentEquipmentRewards.find(talentId);
    return it != balance.talentEquipmentRewards.end() && anyPaid(it->second);
}

void prioritizeTip(std::vector<ChessTip>& tips, std::string_view id)
{
    const auto found = std::ranges::find(tips, id, &ChessTip::id);
    if (found != tips.end() && found != tips.begin())
    {
        std::rotate(tips.begin(), found, found + 1);
    }
}

constexpr std::array<std::string_view, 12> kLoadingTips{
    "點頂列「等級」可花金幣買經驗加快升級，提升高費機率與出戰上限",
    "在「禁」選取滿星角色，點「繼續刷新」可再買同一角色",
    "戰敗或超時無懲罰，可調整陣容重試，主線也可用「改」重抽敵軍",
    "出戰與候補全滿時，拖曳棋子到另一區棋子上即可直接互換",
    "商店金框代表買後升星、藍框代表已持有，拖曳可指定位置",
    "戰前總覽可拖曳交換陣位，開「地圖預覽」能先看敵軍站位",
    "戰鬥點棋子看即時狀態；空白鍵暫停、F 調速、L 開日誌、O 切鏡頭",
    "生命低於 25% 免疫新的眩暈與冰封，回復生命會立刻解凍",
    "點角色右上書籤可收藏，商店刷出時會標記金書籤提醒",
    "內功自動對全體出戰棋子生效，武器防具隨時免費更換",
    "點左上關卡條可開賽程圖，提前預覽敵軍強度與獎勵關卡",
    "介面中帶有虛線底線的詞條皆可懸停或點擊查看完整定義",
};

} // namespace

std::vector<ChessTip> buildChessPreparationTips(
    const ChessSessionState& state,
    const ChessGameContent& content,
    bool mobile)
{
    const auto& balance = content.balance();
    const bool canLevel = state.level < balance.maxLevel;
    const bool bansEnabled = bansAvailable(content, state.talent);
    const bool hasInterest = balance.interestPercent > 0 && balance.interestMax > 0 && !state.campaignComplete;
    const int remainingBans = std::max(0,
        ChessManagementRules::maximumBanCount(state, content) - static_cast<int>(state.bannedRoleIds.size()));

    std::vector<ChessTip> tips;
    tips.reserve(18);

    if (mobile)
    {
        tips.push_back({"touch-preview", "點一下預覽，連點兩下看詳情",
            "試試連點兩下頂列的「等級」，直接查看商店機率。金幣、天賦、羈絆和裝備也能這樣操作。"});
    }

    if (canLevel)
    {
        const auto deployment = buildChessBuyExpDeploymentPreview(state, content);
        const auto nextCapLevel = chessNextDeploymentCapLevel(content, state.level);
        const std::string banNote = balance.banCountPerLevel > 0
            ? std::format("、禁棋名額 +{}", balance.banCountPerLevel)
            : std::string{};
        std::string text;
        if (deployment.next)
        {
            text = std::format("點頂列「等級」可花 {} 金買 {} 經驗；升至 {} 級可將出戰上限增至 {} 名，並提升高費機率{}。",
                balance.buyExpCost, balance.buyExpAmount, state.level + 2, *deployment.next, banNote);
        }
        else if (nextCapLevel)
        {
            text = std::format("點頂列「等級」可花 {} 金買 {} 經驗加快升級；升至 {} 級可多出戰 1 人，每級並提升高費機率{}。",
                balance.buyExpCost, balance.buyExpAmount, *nextCapLevel, banNote);
        }
        else
        {
            text = std::format("點頂列「等級」可花 {} 金買 {} 經驗；升級可提升高費商店機率{}。",
                balance.buyExpCost, balance.buyExpAmount, banNote);
        }
        tips.push_back({"buy-exp", "購買經驗升級", std::move(text)});
    }

    if (balance.starCostMult == 3)
    {
        tips.push_back({"sell-refund", "原價出售不虧金",
            "出售 1–3 星棋子全額退回金幣，穿戴的裝備也會自動回到行囊，前期可安心過渡陣容。"});
    }

    tips.push_back({"shop-refresh", "滿星角色續刷",
        "持有三星或四星後，想再買同一角色可在「禁」選取該角色，點「繼續刷新」。"});

    if (hasInterest)
    {
        tips.push_back({"interest", "主線存款利息",
            std::format("主線勝利按存款結算利息（{}%，上限 {} 金），點頂列「金幣」可查看下一個利息門檻。",
                balance.interestPercent, balance.interestMax)});
    }

    tips.push_back({"defeat-retry", "戰敗無懲罰可重試",
        state.campaignComplete
            ? "戰敗或超時不扣血也不結束棋局，可隨時調整站位、裝備與陣容再次挑戰。"
            : std::format("戰敗或超時可免費調整陣容再戰。點底列「改」可花 {} 金重抽主線敵軍，同一關重抽到第三次時費用封頂。",
                balance.enemyRerollCost(state.enemyRerollsThisFight))});

    tips.push_back({"full-swap", "滿員交換與直接合成",
        "出戰與候補全滿時，拖曳棋子到另一區棋子上仍可直接互換；已有兩枚同名一星棋子時也可直接買第三枚合成。"});

    tips.push_back({"shop-cues", "商店框色與拖曳購買",
        "商店金框表示購買後立即升星，藍框表示已持有；拖曳商店頭像到出戰或候補，可直接指定位置。"});

    if (hasWinGrowth(balance))
    {
        tips.push_back({"win-growth", "勝場永久成長",
            "主線勝利與遠征首勝會讓出戰棋子永久成長屬性；三合升星繼承最高勝場，不會相加。"});
    }

    {
        std::string synergyText = "羈絆只計算出戰陣容，候補與重複同名棋子不重複計點。";
        if (const auto cap = findDeploymentCapacitySynergy(content))
        {
            synergyText += std::format("湊齊「{}」{} 點可額外 +1 出戰上限。", cap->name, cap->threshold);
        }
        tips.push_back({"synergy-rules", "羈絆與出戰名額", std::move(synergyText)});
    }

    if (bansEnabled)
    {
        tips.push_back({"bans", "禁棋壓縮棋池",
            "點頂列「禁」或商店檢視器的「封禁」淘汰不要的角色，可永久壓縮棋池；滿星角色預設不再出現，不佔封禁名額。"});
    }

    if (!state.campaignComplete)
    {
        std::string roadmapText = mobile ? "連點兩下左上關卡條" : "點左上關卡條";
        roadmapText += "可開江湖賽程圖，預覽各關敵軍星級、持械與獎勵關卡。";
        if (hasPaidExtraRewards(content, state.talent))
        {
            roadmapText += "裝備與內功關前可預留金幣選購額外候選。";
        }
        tips.push_back({"roadmap", "預覽賽程與獎勵", std::move(roadmapText)});
    }

    tips.push_back({"bookmarks", "書籤收藏標記",
        "點角色右上書籤可收藏目標棋子，商店刷出時會顯示金書籤，還可在「鑑 → 收藏」預覽潛在羈絆。"});

    if (!balance.challenges.empty())
    {
        tips.push_back({"expedition", "遠征隨時挑戰",
            "「遠征」不推進主線、戰敗無懲罰，陣容成形後可隨時挑戰拿首勝金幣、棋子、升星、裝備或內功。"});
    }

    tips.push_back({"equipment-neigong", "裝備免費換、內功全隊用",
        mobile ? "內功對全體出戰棋子自動生效且不占裝備欄。武器防具可隨時免費更換，連點兩下裝備可查看完整效果。"
               : "內功對全體出戰棋子自動生效且不占裝備欄；武器防具可隨時免費更換，在裝備欄雙擊可直接穿戴。"});

    tips.push_back({"formation-swap", "戰前換位與地圖預覽",
        "在戰前總覽拖曳我方棋子可交換陣位，點「地圖預覽」可先看地形與敵軍站位再佈陣。"});

    tips.push_back({"battle-controls", "戰鬥檢視與快捷鍵",
        "戰鬥中點選棋子可即時查看屬性與狀態，虛線詞條可懸停或點擊看說明；空白鍵暫停、F 調速、L 開日誌、O 切鏡頭。"});

    tips.push_back({"combat-mechanics", "低血免控與兵器熟練度",
        "生命低於 25% 免疫新的眩暈與冰封，回復生命會立即解凍；兵器熟練度同時提升攻速與同類對抗傷害。"});

    // Rotate baseline order gently by fight so players naturally see varied tips across a run.
    if (!tips.empty())
    {
        const std::size_t shift = static_cast<std::size_t>(std::max(0, state.fight)) % tips.size();
        std::rotate(tips.begin(), tips.begin() + static_cast<std::ptrdiff_t>(shift), tips.end());
    }

    // Surface the most contextually useful tip first without interrupting play.
    const bool lostLastBattle = state.lastBattleOutcome == Battle::BattleOutcome::PlayerDefeat
        || state.lastBattleOutcome == Battle::BattleOutcome::Timeout;
    const bool nearInterest = hasInterest
        && ChessProgressionRules::interestGold(state, content) < balance.interestMax
        && state.money >= 7;

    if (lostLastBattle)
    {
        prioritizeTip(tips, "formation-swap");
        prioritizeTip(tips, "defeat-retry");
    }
    else if (canLevel && state.fight <= 3 && state.level <= 1)
    {
        prioritizeTip(tips, "buy-exp");
    }
    else if (bansEnabled && remainingBans >= 2 && state.fight >= 1 && state.fight <= 5)
    {
        prioritizeTip(tips, "bans");
    }
    else if (nearInterest && state.fight >= 2 && state.fight <= 6)
    {
        prioritizeTip(tips, "interest");
    }

    if (mobile && state.fight == 0 && !lostLastBattle)
        prioritizeTip(tips, "touch-preview");
    return tips;
}

std::string buildChessPostBattleTip(
    const BattlePostBattleSummary& summary,
    const ChessGameContent& content,
    const PreparedChessBattle& prepared,
    const ChessPostBattleTipContext& context,
    std::size_t variantSeed)
{
    const auto& balance = content.balance();
    const bool standalone = prepared.kind == PreparedChessBattleKind::Standalone;
    const bool challenge = prepared.kind == PreparedChessBattleKind::Challenge;
    const bool canLevel = context.playerLevel < balance.maxLevel;

    if (summary.outcome == Battle::BattleOutcome::Timeout)
    {
        if (standalone)
        {
            return "貼士：超時判防方勝；可調整陣位、裝備或檢視日誌找出輸出瓶頸";
        }
        return canLevel
            ? "貼士：超時無懲罰；可調整站位、強化輸出或點頂列「等級」購買經驗加快升級再試"
            : "貼士：超時無懲罰；可調整站位、更換裝備或檢視日誌強化輸出後再試";
    }

    if (summary.battleResult != 0)
    {
        if (standalone)
        {
            return "貼士：點右側「日誌」可查看傷害、控制與觸發明細，回對戰頁可調換陣位重打";
        }
        std::vector<std::string> defeatTips{
            canLevel
                ? "貼士：戰敗無懲罰且敵軍不變；可拖曳換位、調整裝備或點頂列「等級」購買經驗再戰"
                : "貼士：戰敗無懲罰且敵軍不變；可拖曳換位、調整裝備或重整陣容再戰",
            "貼士：點右側「日誌」可查看完整傷害、控制與技能觸發紀錄，找出勝負關鍵",
            "貼士：戰前點「地圖預覽」可查看地形與敵軍位置，換位往往能翻轉戰局",
        };
        if (!challenge && !context.campaignComplete)
        {
            defeatTips.push_back(std::format("貼士：遇上剋星陣容時，可在整備底列點「改」花 {} 金重抽下場主線敵軍",
                balance.enemyRerollCost(context.enemyRerollsThisFight)));
        }
        if (balance.starCostMult == 3)
        {
            defeatTips.push_back("貼士：出售 1–3 星棋子全額退金且裝備回囊，可靈活調整陣容應對本關");
        }
        return defeatTips[variantSeed % defeatTips.size()];
    }

    if (standalone)
    {
        static constexpr std::array<std::string_view, 5> standaloneVictoryTips{
            "貼士：點右側「日誌」可依角色與事件類型篩選本場完整戰鬥紀錄",
            "貼士：戰鬥中點選棋子可看即時屬性與狀態；空白鍵暫停、F 調速、L 開日誌、O 切鏡頭",
            "貼士：回對戰頁可拖曳交換我方站位，或更換戰鬥種子重複測試不同對局走勢",
            "貼士：生命低於 25% 免疫新的眩暈與冰封，回復生命會立即解除冰封",
            "貼士：介面中帶有虛線底線的詞條皆可懸停或點擊，查看完整規則定義",
        };
        return std::string(standaloneVictoryTips[variantSeed % standaloneVictoryTips.size()]);
    }

    std::vector<std::string> victoryTips{
        "貼士：滿星後想再買同一角色，可到「禁」選取該角色並點「繼續刷新」",
        "貼士：戰鬥中點選棋子可看即時屬性與狀態；空白鍵暫停、F 調速、L 開日誌、O 切鏡頭",
        "貼士：生命低於 25% 免疫新的眩暈與冰封，回復生命會立即解除冰封",
        "貼士：點右側「日誌」可依角色與事件類型篩選本場完整戰鬥紀錄",
    };
    if (canLevel)
    {
        const auto nextCap = chessNextDeploymentCapLevel(content, context.playerLevel);
        victoryTips.insert(victoryTips.begin(), nextCap
            ? std::format("貼士：點整備頂列「等級」可花 {} 金買 {} 經驗加快升級，升至 {} 級可多出戰 1 人",
                balance.buyExpCost, balance.buyExpAmount, *nextCap)
            : std::format("貼士：點整備頂列「等級」可花 {} 金買 {} 經驗，提高高費棋子商店機率",
                balance.buyExpCost, balance.buyExpAmount));
    }
    if (!context.campaignComplete)
    {
        victoryTips.push_back("貼士：點整備左上關卡條可開賽程圖，提前查看敵軍持械、強敵與獎勵關卡");
    }
    if (balance.starCostMult == 3)
    {
        victoryTips.push_back("貼士：出售 1–3 星棋子原價退金且裝備退回行囊，換陣零損耗");
    }
    if (!context.campaignComplete && balance.interestPercent > 0 && balance.interestMax > 0)
    {
        victoryTips.push_back(std::format("貼士：主線勝利按存款發放利息（{}%，上限 {} 金），點頂列「金幣」看門檻",
            balance.interestPercent, balance.interestMax));
    }
    if (!balance.challenges.empty())
    {
        victoryTips.push_back("貼士：「遠征」不推進主線、戰敗無懲罰，陣容成形後可隨時挑戰拿首勝獎勵");
    }
    return victoryTips[variantSeed % victoryTips.size()];
}

std::span<const std::string_view> chessLoadingTips()
{
    return kLoadingTips;
}

} // namespace KysChess
