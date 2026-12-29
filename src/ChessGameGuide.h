#ifndef KYS_SRC_CHESS_GAME_GUIDE_H
#define KYS_SRC_CHESS_GAME_GUIDE_H

#include "ChessGameContent.h"
#include "ChessNeigong.h"
#include "battle/BattleAttackForm.h"
#include "ChessGlossary.h"
#include "ChessManagementRules.h"

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <vector>

namespace KysChess
{

enum class ChessGameGuideLineTone { Standard, Information, Highlight };

struct ChessGameGuideLine
{
    std::string text;
    ChessGameGuideLineTone tone = ChessGameGuideLineTone::Standard;
};

struct ChessGameGuideSection
{
    std::string title;
    std::vector<ChessGameGuideLine> lines;
};

inline std::vector<ChessGameGuideSection> buildChessGameGuideSections(
    const ChessGameContent& content, std::optional<ChessTalentId> selectedTalent = std::nullopt)
{
    using Tone = ChessGameGuideLineTone;
    const auto& balance = content.balance();
    const auto& neigong = content.neigongConfig();
    const auto talentId = selectedTalent.value_or(balance.defaultTalent);
    const auto& talent = balance.talent(talentId);
    std::string prices;
    for (int tier = 0; tier < static_cast<int>(balance.tierPrices.size()); ++tier)
    {
        if (!prices.empty()) prices += "、";
        prices += std::format("{}費 {}金", tier + 1, balance.tierPrices[tier]);
    }

    auto equipmentRewards = balance.playerEquipmentRewards;
    if (const auto extra = balance.talentEquipmentRewards.find(talentId); extra != balance.talentEquipmentRewards.end())
        equipmentRewards.insert(equipmentRewards.end(), extra->second.begin(), extra->second.end());
    const auto equipmentRewardText = equipmentRewards.empty()
        ? std::string("固定獎勵：本局沒有固定裝備獎勵；可查看遠征的獎勵內容")
        : std::format("固定獎勵：共 {} 次，最早第 {} 關，最高 {} 階；已計入本局天賦",
            equipmentRewards.size(), std::ranges::min(equipmentRewards, {}, &BalanceConfig::PlayerEquipmentReward::fight).fight,
            std::ranges::max(equipmentRewards, {}, &BalanceConfig::PlayerEquipmentReward::maxTier).maxTier);
    const auto legendaryShopText = balance.legendaryShop.unlockFight <= 0
        ? std::string("神兵商店：本局未開放")
        : std::format("神兵商店：通過第 {} 關後，所有天賦皆可點選「商店」旁的「神兵商店」選購傳說裝備，每件 {} 金",
            balance.legendaryShop.unlockFight, balance.legendaryShop.price);
    const bool bansEnabled = balance.banBaseCount > 0 || balance.banCountPerLevel > 0
        || !balance.banUnlocks.empty() || talent.openingBans > 0;

    return {
        {"基本流程", {
            {"整備 → 戰前總覽 → 自動戰鬥 → 領取獎勵", Tone::Highlight},
            {"整備時招募棋子、安排出戰與候補、分配裝備；點擊棋子，在右側檢視器查看屬性與操作"},
            {balance.bossInterval > 0
                ? std::format("主線共 {} 關，每 {} 關一場強敵戰。戰敗或超時無懲罰，可調整陣容重試本關", balance.totalFights, balance.bossInterval)
                : std::format("主線共 {} 關，本難度不設固定強敵戰。戰敗或超時無懲罰，可調整陣容重試本關", balance.totalFights), Tone::Information},
            {std::format("點「改」重抽主線敵軍。首次 {} 金，第二次 {} 金，第三次起每次 {} 金。主線過關後重計",
                balance.enemyRerollCost(0), balance.enemyRerollCost(1), balance.enemyRerollCost(2)), Tone::Information},
            {"點整備左上關卡條可開江湖賽程圖，提前預覽各關敵軍星級、持械與獎勵時程"},
            {std::format("主線勝利獲得 {} 經驗；強敵勝利獲得 {} 經驗；金幣、利息與額外羈絆收入可在整備頂列查看", balance.battleExp, balance.bossBattleExp)},
            {"戰前總覽顯示雙方計入開戰加成的數值。點選棋子開啟角色詳情，也可直接點選裝備、羈絆或內功查看效果"},
            {"可直接點選「開始戰鬥」，或拖曳我方棋子到另一列交換陣位，也可使用「地圖預覽」。載入時也可先選，資源就緒且關閉詳情後便會繼續"},
            {"開啟系統設定「戰前點擊空白處繼續」後，也可點擊總覽的空白處開戰"},
        }},
        {"棋子與升星", {
            {std::format("商店有 {} 個欄位；價格為 {}", balance.shopSlotCount, prices), Tone::Highlight},
            {"電腦上懸停可預覽，點擊卡片可固定檢視；直接點金幣價格即可購買，雙擊或拖曳頭像至出戰／候補也可購買"},
            {"商店金框代表購買後立即升星，藍框代表已持有；點角色右上書籤可收藏，商店刷出時會標記提醒，並可在「鑑 → 收藏」預覽潛在羈絆"},
            {"一般刷新時，1–4 費優先避開上批未購買的角色，同費沒有其他選擇時仍可出現。若某一費用的棋子全數封禁或滿星不刷，其他費用按原權重比例分配機率", Tone::Information},
            {"一般合成：三枚相同角色、相同星級自動合成下一星，通常可合成至三星；已有兩枚同名一星棋子時，滿員也能直接購買第三枚合成"},
            {"出戰與候補全滿時，拖曳棋子到另一區棋子上仍可直接交換；點候補列雙箭頭可切換單擊上下陣"},
            {talentId == ChessTalentId::Protagonist
                ? "入局：小蝦米固定出戰且不可出售，勝場成長加倍；通過第 3 關自動升至二星，整備時可選定本門並向二星以上同伴拜師學藝"
                : std::format("出售價值按費用計算，每增加一星乘 {}{}；出售會歸還棋子所穿戴的裝備",
                    balance.starCostMult, balance.starCostMult == 3 ? "（1–3 星全額退金）" : "")},
            {talentId == ChessTalentId::Protagonist
                ? std::format("出售價值按費用計算，每增加一星乘 {}{}；出售會歸還棋子所穿戴的裝備（小蝦米不可出售）",
                    balance.starCostMult, balance.starCostMult == 3 ? "（1–3 星全額退金）" : "")
                : "主線勝利或首次通關遠征時，所有出戰棋子勝場 +1；合成取最高勝場，不會把三枚的勝場相加",
                talentId == ChessTalentId::Protagonist ? Tone::Standard : Tone::Information},
            {std::format("基礎勝場成長：生命 +{}、攻擊 +{}、防禦 +{}、兵器熟練度 +{}、輕功 +{}；小數累計後取整，天賦可再調整成長",
                balance.fightWinGrowthHP, balance.fightWinGrowthAtk, balance.fightWinGrowthDef, balance.fightWinGrowthWeapon, balance.fightWinGrowthSpeed)},
        }},
        {"金幣與等級", {
            {std::format("開局 {} 金；刷新商店 {} 金；購買經驗 {} 金換 {} 點", balance.initialMoney, balance.refreshCost, balance.buyExpCost, balance.buyExpAmount), Tone::Highlight},
            {balance.interestPercent > 0
                ? std::format("主線勝利結算利息：目前存款 × {}%，小數捨去，上限 {} 金；不是每次刷新或每場遠征都發放", balance.interestPercent, balance.interestMax)
                : "本難度不計存款利息", Tone::Information},
            {std::format("主線金幣隨進度成長，強敵額外 +{} 金；頂列「金幣與利息」會列出本關預計收入及下一個利息門檻", balance.bossRewardBonus)},
            {std::format("最高 {} 級；等級出戰容量最多 {} 人，智將五人門檻另加一名；候補可放 {} 人，開戰至少需要一名且不可超員",
                balance.maxLevel + 1, ChessManagementRules::maximumDeploymentAtLevel(content, balance.maxLevel), balance.benchSize)},
            {"滑鼠移到頂列「等級」或觸控點一下，可預覽升級效果並購買經驗。滑鼠點一下或觸控連點兩下，可比較目前與下一級的商店機率。費用色彩與棋子名稱一致"},
            {"鎖定商店可保留目前商品到下一回合；合成、出售及經驗支出都會影響後續購買安排"},
        }},
        {"羈絆與禁棋", {
            {"羈絆以出戰陣容計算；候補不提供羈絆，重複角色不當成不同成員", Tone::Highlight},
            {"圖示旁的 2/4 表示目前計點與目標門檻；點擊圖示開啟完整羈絆一覽，查看成員、已啟動及下一階效果"},
            {"江南七怪按出戰成員的星級計點。合縱會調整羈絆計點及門檻，實際數字以本局羈絆一覽為準", Tone::Information},
            {bansEnabled
                ? std::format("一般禁棋：開局 {} 個名額，每升級增加 {} 個。頂列「禁」可雙擊未滿星棋子封禁，滿星棋子須點「永久封禁」並確認。也可選中商店棋子後按右下「封禁」", balance.banBaseCount, balance.banCountPerLevel)
                : "本局沒有一般禁棋名額或額外禁棋獎勵"},
            {bansEnabled ? "禁棋會影響後續抽取，不會移除已持有棋子，也不會立刻替換目前商店商品；已禁角色不能解除" : "不同難度及天賦可能開放禁棋，規則依本局設定"},
            {"持有三星或四星棋子後，商店預設不再刷出該角色，不佔封禁名額。在頂列「禁」選取角色，點「繼續刷新」或「停止刷新」可個別切換。售出最後一枚滿星棋子後恢復一般刷新，永久封禁仍有效"},
            {std::format("額外禁棋：關卡獎勵共 {} 段；本天賦開局另提供 {} 個；獎勵會列明可禁費用，可選擇放棄剩餘名額", balance.banUnlocks.size(), talent.openingBans)},
        }},
        {"裝備與內功", {
            {"每枚棋子各有一個武器與防具欄；在「裝備」免費分配或更換，雙擊裝備格可直接穿戴，點圖示查看完整效果與專屬加成", Tone::Highlight},
            {equipmentRewardText, Tone::Information},
            {legendaryShopText},
            {balance.bossInterval > 0
                ? std::format("擊敗強敵後可選一門內功。最多有 {} 門免費候選，選擇額外候選需 {} 金", neigong.choiceCount, neigong.additionalOptionCost)
                : "本難度沒有固定強敵內功獎勵；其他獎勵以各關說明為準"},
            {"內功自動對全隊生效，不占裝備欄。點選整備頂列的書本圖示查看已獲得的內功，或在圖鑑按品階比較效果"},
            {"改為遠程或扇形氣浪會同時改變普攻與絕招形態；普攻近戰化只改變普攻"},
        }},
        {"遠征與對戰", {
            {balance.challenges.empty() ? "本局沒有遠征挑戰"
                : std::format("遠征共 {} 關，不推進主線且戰敗無懲罰；首次勝利可領取該關獎勵，重打不重複發獎或累加勝場", balance.challenges.size()), Tone::Highlight},
            {talentId == ChessTalentId::Protagonist
                ? "入局的「五絕論劍」會取代一般遠征獎勵：二星小蝦米與兩名不同的本門原生成員一同出戰並獲勝即可升至三星，錯過可重挑"
                : "挑戰前可切換頁籤查看敵人、獎勵與戰場；不同關卡可能提供金幣、棋子、升星、內功或裝備"},
            {"主線強敵遇阻時，可先挑戰早期遠征（如大勝關外、聚賢莊內、慕容世家）領取獎勵與累計勝場來強化陣容"},
            {"離線對戰需使用困難模式、處於整備階段的進度；由整備底列進入", Tone::Information},
            {"匯出自己的對戰檢查點，或匯入對手存檔並驗證；確認雙方陣容及戰鬥種子後開戰"},
            {"離線對戰使用獨立戰鬥，不消耗主線進度、不改變金幣，也不累加主線勝場或獎勵"},
        }},
        {"戰鬥與日誌", {
            {"攻擊是棋子的屬性，與招式威力、目標防禦等共同決定傷害"},
            {"武功傷害指普攻與絕招直接命中的傷害。武功增傷對兩者都有效"},
            {"主擊是" + std::string(chessTermDefinition(ChessTerm::MainHit).description)},
            {"主擊命中會造成眩暈。若目標已眩暈，普攻保留較長的時間，絕招則延長眩暈。已開始的攻擊仍會發出"},
            {"眩暈與冰封期間無法自行移動或開始出招。「下次出招」的倒數會在解除後繼續。生命低於25%時免疫新的眩暈與冰封，回復生命會立即解除冰封"},
            {"打擊傷害包含武功傷害，也包含劍氣追擊與返還傷害"},
            {"持續傷害只計中毒與流血。招式附帶的中毒會另行結算"},
            {"火焰刀法的火區會反覆造成效果傷害。純粹傷害與處決傷害也屬於效果傷害"},
            {"扇形向前掃，環形從自身向外擴散。武功說明列出波前行程與威力衰減"},
            {"連鎖每次跳向範圍內最近的敵人。同一次連鎖只會擊中每人一次"},
            {"近戰絕招強化追擊，並由命中點附近的敵人分攤追加傷害"},
            {content.attackTags().melee.guardEnabled() ? "近戰護身：" + meleeGuardDescription : "本局未啟用近戰護身"},
            {std::string(chessTermDefinition(ChessTerm::Chance).description)},
            {"遠程以彈道攻擊。標有貫穿的彈道命中後繼續飛行，可擊中後方敵人"},
            {"佈陣預設開啟；在戰前總覽拖曳我方棋子即可交換陣位，也可進入「地圖預覽」查看或調整位置", Tone::Highlight},
            {"在地圖預覽拖曳空地移動鏡頭，點選棋子查看狀態，點空地取消。拖曳或依序點選兩枚我方棋子可交換陣位"},
            {"開戰後自動戰鬥，右上圖示可切換速度、視角、鏡頭及暫停；點選棋子可即時查看屬性與狀態，空白鍵暫停、F 切換速度、L 開啟日誌、O 切換鏡頭"},
            {"日誌隨時可開啟，戰鬥會繼續，內容即時更新；需要仔細閱讀時，可在日誌內暫停戰鬥", Tone::Information},
            {"用我方、敵方及事件類型篩選；捲動到較早內容會關閉「追蹤最新」；重新勾選即可跟隨新事件"},
            {"關閉日誌保留當前暫停狀態；若戰鬥已結束，關閉日誌後才進入戰後總覽"},
            {"攻速（次/秒）決定普攻與絕招的出招頻率：由基礎攻速（近戰 0.40／其他 0.30）加上輕功與招式對應兵器熟練度（每 25 點 +0.10 次/秒），再套用攻速加成或減益"},
            {"兵器熟練度（拳掌／御劍／耍刀／奇門）除提升對應武學攻速外，攻守雙方承受同類武學時也會比較熟練度，每差 4 點增減 1% 傷害（上限 ±15%）"},
            {"日誌與介面中的秒數皆以標準 1 倍速戰鬥時間計算；調速、命中停格、慢動作及畫面更新率不會改變結算"},
        }},
        {"操作與存檔", {
            {"整備底列可直接存檔、讀檔；頂列「系統」包含設定、遊戲說明及返回開頭", Tone::Highlight},
            {"一般存檔在整備階段使用；主線或遠征戰鬥結束、領完所有獎勵並回到整備後，才會更新自動檔"},
            {"跨裝置接續請使用外部存檔匯出／匯入；離線對戰的匯入功能是載入對手，不會替換你的主線進度", Tone::Information},
            {"點「收起」可回到擂鼓山；點右上「整備」或按 Q 可重新開啟，保留目前棋局"},
            {"電腦可懸停查看提示、點擊固定內容；觸控請點選項目後使用畫面上的操作按鈕"},
            {"本說明頂部頁籤直接切換章節；方向鍵可切換章節，PageUp／PageDown 或滾輪翻閱長文，返回關閉說明"},
        }},
    };
}

} // namespace KysChess

#endif // KYS_SRC_CHESS_GAME_GUIDE_H
