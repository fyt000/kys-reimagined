#ifndef KYS_SRC_CHESS_BALANCE_H
#define KYS_SRC_CHESS_BALANCE_H

#include <filesystem>
#include "ChessDiagnostics.h"
#include "ChessBattleTerms.h"
#include "ChessTalent.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <limits>
#include <map>
#include <string>
#include <vector>

namespace YAML
{
class Node;
}

namespace KysChess
{

enum class Difficulty : std::uint8_t
{
    Easy,
    Normal,
    Hard
};

struct BattlePieceDef
{
    int roleId = -1;
    int star = 1;
    int weaponId = -1;
    int armorId = -1;
};

struct BalanceConfig
{
    ChessTalentId defaultTalent = ChessTalentId::DivineArms;
    std::vector<ChessTalentId> availableTalents = { ChessTalentId::DivineArms };
    std::map<ChessTalentId, ChessTalentDefinition> talents = {
        { ChessTalentId::DivineArms, {} }
    };

    // Star scaling
    double starHPMult = 0.80;
    double starAtkMult = 0.80;
    double starDefMult = 0.50;
    double starMartialMult = 0.50;
    double starSpdMult = 0.25;
    int starFlatHP = 200;
    int starFlatAtk = 15;
    int starFlatDef = 10;

    // Per-instance growth
    double fightWinGrowthHP = 15.0;
    double fightWinGrowthAtk = 2.0;
    double fightWinGrowthDef = 2.0;
    double fightWinGrowthWeapon = 0.0;
    double fightWinGrowthSpeed = 0.0;

    // Economy
    int initialMoney = 20;
    int refreshCost = 2;
    int enemyRerollBaseCost = 3;
    int buyExpCost = 5;
    int buyExpAmount = 5;
    int battleExp = 4;
    int bossBattleExp = 8;
    int rewardBase = 3;
    int rewardGrowth = 12;
    int bossRewardBonus = 3;
    int interestPercent = 10;
    int interestMax = 3;

    static constexpr int maxEnemyRerollMultiplier = 3;
    int enemyRerollCost(int previousRerolls) const
    {
        return enemyRerollBaseCost * (1 + std::min(previousRerolls, maxEnemyRerollMultiplier - 1));
    }

    // Chess cost
    std::array<int, 5> tierPrices = { 1, 2, 3, 4, 5 };
    int starCostMult = 3;

    // Progression
    std::vector<int> expTable = { 4, 6, 10, 14, 18, 22, 26, 32, 38 };
    int maxLevel = 9;
    int benchSize = 10;
    int minBattleSize = 2;
    int shopSlotCount = 5;
    int banBaseCount = 0;
    int banCountPerLevel = 0;

    // Forced ban reward: after winning fight N (1-indexed), offer X immediate bans for tiers up to Y
    struct BanUnlock
    {
        int afterFight;
        int slots;
        int maxTier;
    };

    std::vector<BanUnlock> banUnlocks;

    // Fights where enemies should have no synergy (1-indexed fight numbers)
    std::vector<int> noSynergyFights;

    // Shop weights [level][tier]
    std::array<std::array<int, 5>, 10> shopWeights = { {
        { 100, 0, 0, 0, 0 },
        { 70, 30, 0, 0, 0 },
        { 60, 35, 5, 0, 0 },
        { 50, 35, 15, 0, 0 },
        { 40, 35, 23, 2, 0 },
        { 33, 30, 30, 7, 0 },
        { 30, 30, 30, 10, 0 },
        { 24, 30, 30, 15, 1 },
        { 22, 30, 25, 20, 3 },
        { 19, 25, 25, 25, 6 },
    } };

    // Enemy table: per-round list of {tier, star} pairs
    struct EnemySlot
    {
        int tier = 1;
        int star = 1;
    };

    std::vector<std::vector<EnemySlot>> enemyTable;

    // Stage progress
    int totalFights = 28;
    int bossInterval = 4;

    // Legendary equipment shop
    struct LegendaryShopConfig
    {
        int unlockFight = 0;
        int price = 40;
    };

    LegendaryShopConfig legendaryShop;

    // Enemy equipment progression
    struct EnemyEquipmentLevel
    {
        int fight;
        int maxTier;
        int count;
        bool equipBoth = false;
    };

    std::vector<EnemyEquipmentLevel> enemyEquipmentLevels;

    // Player equipment rewards
    struct PlayerEquipmentReward
    {
        int fight{ };
        int maxTier{ };
        int choices{ };
        int additionalOptionCost{ };
        int minTier = 1;
    };

    std::vector<PlayerEquipmentReward> playerEquipmentRewards;
    std::map<ChessTalentId, std::vector<PlayerEquipmentReward>> talentEquipmentRewards;

    const ChessTalentDefinition& talent(ChessTalentId id) const { return talents.at(id); }
    const ChessTalentDefinition& protagonist() const { return talent(ChessTalentId::Protagonist); }

    bool allowsTalent(ChessTalentId id) const
    {
        return std::ranges::contains(availableTalents, id);
    }

    // Expedition challenges
    enum class ChallengeRewardType
    {
        Gold,
        GetPiece,
        GetNeigong,
        StarUp1to2,
        StarUp2to3,
        GetEquipment,
        GetSpecificEquipment
    };

    struct ChallengeReward
    {
        ChallengeRewardType type{ };
        int value = 0;
        int value2 = 0;
    };

    using ChallengeEnemy = BattlePieceDef;

    struct ChallengeDef
    {
        std::string name;
        std::string description;
        std::vector<ChallengeEnemy> enemies;
        std::vector<ChallengeReward> rewards;
    };

    std::vector<ChallengeDef> challenges;
};

enum class ChessTalentFactKind
{
    Equipment,
    TalentEquipment,
    Shop,
    Mechanic,
};

struct ChessTalentFactRow
{
    std::string category;
    std::string label;
    std::string value;
    ChessTalentFactKind kind{ };
    int fight{ };
};

struct ChessTalentPresentation
{
    std::string tagline;
    std::string description;
    std::vector<ChessTalentFactRow> facts;
};

inline std::string formatChessTalentPercent(double ratio)
{
    auto result = std::format("{:.2f}", ratio * 100.0);
    while (!result.empty() && result.back() == '0')
    {
        result.pop_back();
    }
    if (!result.empty() && result.back() == '.')
    {
        result.pop_back();
    }
    result += '%';
    return result;
}

inline std::string formatChessTalentRange(int minValue, int maxValue, std::string_view unit)
{
    return minValue == maxValue
        ? std::format("{}{}", minValue, unit)
        : std::format("{}～{}{}", minValue, maxValue, unit);
}

inline int chessEquipmentRewardFreeChoices(
    const BalanceConfig::PlayerEquipmentReward& reward, ChessTalentId talent, bool talentReward)
{
    return reward.choices + (talent == ChessTalentId::DivineArms && !talentReward ? 1 : 0);
}

inline void appendChessTalentEquipmentFacts(
    std::vector<ChessTalentFactRow>& facts,
    const std::string& category,
    const std::vector<BalanceConfig::PlayerEquipmentReward>& rewards,
    ChessTalentFactKind kind,
    ChessTalentId talent)
{
    if (rewards.empty())
    {
        facts.push_back({
            category,
            "—",
            "無配置",
            kind,
            std::numeric_limits<int>::max(),
        });
        return;
    }

    for (const auto& reward : rewards)
    {
        facts.push_back({
            category,
            std::format("第{}關", reward.fight),
            std::format(
                "{} · 免費{}選1",
                formatChessTalentRange(reward.minTier, reward.maxTier, "階"),
                chessEquipmentRewardFreeChoices(reward, talent, kind == ChessTalentFactKind::TalentEquipment)),
            kind,
            reward.fight,
        });
    }
}

inline ChessTalentPresentation buildChessTalentPresentation(
    const BalanceConfig& balance,
    ChessTalentId id)
{
    const auto& talent = balance.talent(id);
    ChessTalentPresentation result{
        .tagline = chessTalentTagline(id),
        .description = talent.description,
    };
    const auto appendMechanic = [&result](
                                    std::string category,
                                    std::string label,
                                    std::string value)
    {
        result.facts.push_back({
            std::move(category),
            std::move(label),
            std::move(value),
            ChessTalentFactKind::Mechanic,
        });
    };
    if (id == ChessTalentId::DivineArms)
    {
        appendChessTalentEquipmentFacts(
            result.facts,
            "基本獎勵",
            balance.playerEquipmentRewards,
            ChessTalentFactKind::Equipment,
            id);

        const auto extra = balance.talentEquipmentRewards.find(id);
        if (extra == balance.talentEquipmentRewards.end())
        {
            appendChessTalentEquipmentFacts(
                result.facts,
                "天賦額外",
                std::vector<BalanceConfig::PlayerEquipmentReward>{ },
                ChessTalentFactKind::TalentEquipment,
                id);
        }
        else
        {
            appendChessTalentEquipmentFacts(
                result.facts,
                "天賦額外",
                extra->second,
                ChessTalentFactKind::TalentEquipment,
                id);
        }
        result.facts.push_back({
            "神兵商店",
            balance.legendaryShop.unlockFight > 0 ? std::format("第{}關後", balance.legendaryShop.unlockFight) : "未開放",
            std::format("所有天賦皆可購買，每件{}金", balance.legendaryShop.price),
            ChessTalentFactKind::Shop,
            balance.legendaryShop.unlockFight > 0 ? balance.legendaryShop.unlockFight : std::numeric_limits<int>::max(),
        });
        std::stable_sort(
            result.facts.begin(),
            result.facts.end(),
            [](const auto& left, const auto& right)
            {
                return left.fight < right.fight;
            });
    }

    switch (id)
    {
    case ChessTalentId::DivineArms:
        break;
    case ChessTalentId::LateBloomer:
    {
        appendMechanic("選定培養", "每局一次", "在持有棋子面板選定對象，不限費用與星級。選定後不可更換，出售不退還名額");
        appendMechanic("突破四星", std::format("三星 + {}勝", talent.evolutionWins),
            "達成條件自動突破四星並套用升星加成。勝場計入既有勝場、出戰主線勝利與遠征首勝");
        appendMechanic("合成繼承", "保留資格", "合成時保留培養資格並取最高勝場；第二枚同名棋子不會獲得資格");
        std::string shields;
        for (int tier = 0; tier < 5; ++tier)
        {
            if (talent.evolutionStatusShields[tier] <= 0) continue;
            if (!shields.empty()) shields += "、";
            shields += std::format("{}費 {}", tier + 1, BattleTerms::formatBattleSeconds(talent.evolutionStatusShields[tier]));
        }
        if (!shields.empty())
            appendMechanic("低費護盾", "四星開場", std::format("突破後開場獲得狀態護盾（{}），可抵銷負面狀態時間", shields));
        break;
    }
    case ChessTalentId::Gambler:
        appendMechanic("開局禁棋", std::format("額外{}名", talent.openingBans),
            std::format("開局額外封禁 {} 名{}棋子",
                talent.openingBans, formatChessTalentRange(talent.banMinTier, talent.banMaxTier, "費")));
        appendMechanic("累積賭運", std::format("前{}關 · 付費刷新", talent.luckLastFight),
            std::format("付費刷新隨機使一名未滿層的{}棋子 +{} 層（優先出戰）。每層 +{}% 機率，上限 {} 層（{}%），升星合併",
                formatChessTalentRange(talent.luckMinTier, talent.luckMaxTier, "費"),
                talent.luckPerRefresh,
                talent.luckChancePerStack,
                talent.luckStackCap,
                talent.luckChance(talent.luckStackCap)));
        appendMechanic("機率重擲", "判定失敗時",
            "戰鬥中機率效果失敗時，依賭運機率獲得重擲機會，以原成功率再判一次");
        appendMechanic("致命免死", "每戰一次",
            std::format("受致命傷害時依賭運判定，成功保留 {} 生命、無敵 {}，並立即嘗試施放絕招",
                talent.luckSurvivalHp,
                BattleTerms::formatBattleSeconds(talent.luckInvincibleFrames)));
        break;
    case ChessTalentId::Backbone:
        appendMechanic("開局轉費", std::format("改為{}費", talent.targetTier),
            std::format("任選一名非{}費棋子永久轉為{}費，並調整基礎屬性與武功威力；亦可維持原棋池",
                talent.targetTier, talent.targetTier));
        appendMechanic("開場內力", std::format("{}費友軍", talent.targetTier),
            std::format("出戰的非{}費友軍每高出 1 星，所有{}費友軍開場 +{} 內力（最多計 {} 星，最高 +{}）",
                talent.targetTier,
                talent.targetTier,
                talent.mpPerExtraStar,
                talent.extraStarCap,
                talent.mpPerExtraStar * talent.extraStarCap));
        appendMechanic("攻防強化", std::format("{}費友軍", talent.targetTier),
            std::format("同上星級，每星攻防各 +{} 次（各最多 {} 次）：直接傷害 +{}%、受擊減傷 -{}%，攻防獨立消耗",
                talent.strengtheningChargesPerExtraStar,
                talent.strengtheningChargesPerExtraStar * talent.extraStarCap,
                talent.strengtheningDamagePercent,
                talent.strengtheningDamagePercent));
        appendMechanic("定向增援", std::format("升至{}星時", talent.guaranteeStar),
            std::format("未封禁的{}費棋子升至{}星後，下次刷新必出 {} 枚同名棋子（封禁或升至 3 星時取消）",
                talent.targetTier, talent.guaranteeStar, talent.guaranteeCount));
        break;
    case ChessTalentId::Protagonist:
        appendMechanic("初入江湖", "勝場屬性成長加倍",
            "小蝦米固定出戰，佔一名額，可換位、不可出售。整備時選定一個羈絆為本門，本局不變");
        appendMechanic("拜師學藝", "普攻、絕招各限一次",
            "向二星以上同伴拜師，可拜同一人兩次。換招立即生效，沿用自身威力。"
            "學普攻只換羅漢拳，無武功特效。保留野球拳可享勝場加傷，三星可開關獨行");
        appendMechanic("傳承羈絆", "每次選一個，不可重複",
            "可傳承師父的一個羈絆，包含人物關係，列為本門選項的羈絆除外。無可選時只學招式。小蝦米二星起計入普攻所選的羈絆，三星起計入絕招所選的羈絆");
        appendMechanic("五絕論劍", "取代一般遠征獎勵",
            "通過第三關升至二星。與兩名不同的本門原生成員一同戰勝五絕論劍，升至三星。可重挑");
        break;
    case ChessTalentId::Alliance:
        appendMechanic("開局結盟", std::format("永久 +{} 計點", talent.selectedComboBonus),
            std::format("任選一個一般羈絆永久 +{} 人計點，無需額外上場，亦可稍後於整備介面補選；獨行羈絆不適用",
                talent.selectedComboBonus));
        appendMechanic("高階降檻", std::format("門檻 -{} 人", talent.thresholdReduction),
            std::format("所有原始門檻達 {} 人以上的羈絆，啟用需求永久降低 {} 人",
                talent.reducedThresholdMinimum, talent.thresholdReduction));
        appendMechanic("疊加規則", "共通計算",
            "結盟加點與成員、星級及裝備計點合併計算，並可與高階降檻同時生效");
        break;
    }
    return result;
}

inline std::string chessTalentDescription(const BalanceConfig& balance, ChessTalentId id)
{
    const auto presentation = buildChessTalentPresentation(balance, id);
    std::string description = presentation.description;
    for (const auto& fact : presentation.facts)
    {
        description += std::format("\n{}｜{}：{}", fact.category, fact.label, fact.value);
    }
    return description;
}

class ChessBalance
{
public:
    static const char* difficultyConfigSuffix(Difficulty d);
    static const char* difficultyDisplayNameTraditional(Difficulty d);
};

bool parseBattlePieceNode(
    const YAML::Node& node,
    BattlePieceDef& out,
    const std::string& context,
    const ChessDiagnosticSink& diagnostics = { });
bool loadBalanceConfig(
    const std::filesystem::path& balancePath,
    const std::filesystem::path& challengePath,
    const ChessTextConverter& toTraditional,
    const ChessDiagnosticSink& diagnostics,
    BalanceConfig& out);

}    // namespace KysChess

#endif // KYS_SRC_CHESS_BALANCE_H
