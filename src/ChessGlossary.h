#ifndef KYS_SRC_CHESS_GLOSSARY_H
#define KYS_SRC_CHESS_GLOSSARY_H

#include "ChessBattleEffectTypes.h"
#include "ChessBattleTerms.h"
#include "ChessSynergyRules.h"
#include "battle/BattleLimits.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace KysChess
{
enum class ChessTerm
{
    DamageReturn, ProjectileCounter, BlockCounter, SkillDamage, GuaranteedHit, PureDamage,
    Shield, StatusShield, ControlShield, Lifesteal, Pierce, ClearProjectile, ExecuteDamage,
    PhysicalDamage, PoisonDamage, BleedDamage, EffectDamage, MeleeGuard, DamageOverTime, Afterimage, ControlResistance, Stun, Ice, Injury, AttackInterval, ReadyNext,
    Block, Dodge, AttackSpeed, WeaponProficiency, MainHit, Chance, ExclusiveEffect,
    Slide, Blink, ReturnWind, BoneTraining, WillowForce, NineYinHealing, SoulShift, CombinedVolumes, Count
};

enum class ChessTermCategory { Mechanic, Damage, Benefit, Debuff };

struct ChessTermDefinition
{
    ChessTermCategory category;
    std::string_view label;
    std::string_view description;
    std::array<std::string_view, 2> alternates{};
};

inline const std::string meleeGuardDescription =
    "主擊扣除目標生命後，短時間內受到其他敵人的打擊傷害降低。每招限一次，再次觸發更新目標與時間。";

inline const std::string dodgeDescription = std::format(
    "讓來襲攻擊落空，避免該擊的傷害與命中效果。計入賭運重擲後，閃避率上限為{}%。",
    Battle::kBattleDodgeChanceCapPct);

inline const std::string blockDescription = std::format(
    "命中後判定，成功時抵銷該擊的傷害。已觸發的命中效果照常生效。計入賭運重擲後，格擋率上限為{}%。",
    Battle::kBattleBlockChanceCapPct);

inline const std::string injuryDescription = std::format(
    "每人最多{}層，可一次淨化。受內傷者下次普攻或施放絕招後，消耗全部層數，依該招威力承受效果傷害。"
    "\n九陰2點　每層{}%（至少{}點）\n九陰4點　每層{}%（至少{}點）",
    Battle::kInternalInjuryStackLimit, SynergyRules::nineYin(2).injuryPct, SynergyRules::nineYin(2).minimumDamage,
    SynergyRules::nineYin(4).injuryPct, SynergyRules::nineYin(4).minimumDamage);

inline const std::string boneTrainingDescription = std::format(
    "普攻出招時疊加1層，多段或命中多人也只算一次。疊滿{}層時，攻擊、防禦、輕功各提高{}%。換卷後保留至戰鬥結束。",
    SynergyRules::NineYin::trainingLimit, SynergyRules::NineYin::trainingPct * SynergyRules::NineYin::trainingLimit);

inline const std::string nineYinHealingDescription = std::format(
    "每次普攻出招時回復自身最大生命的{}%，不按命中次數計算。普攻或絕招的主擊命中時，對每名敵人各施加1層內傷，每招對同一人限一次。",
    SynergyRules::NineYin::healPct);

inline const std::string returnWindDescription = std::format(
    "自動絕招也可觸發。主擊命中原目標時，勁風從目標後方最多{}單位捲回出招處，傷害按出招時的輕功計算。",
    SynergyRules::windExtensionUnits);

inline const std::array chessGlossary{
    ChessTermDefinition{ChessTermCategory::Damage, "武功傷害返還", "受到普攻或絕招時，按武功傷害的一定比例反傷。返還的傷害屬於打擊傷害。"},
    ChessTermDefinition{ChessTermCategory::Mechanic, "彈道回擊", "受符合條件的彈道命中時，向攻擊者發出回擊彈道。來襲命中照常結算。", {"回擊彈道", "彈道回擊機率"}},
    ChessTermDefinition{ChessTermCategory::Mechanic, "格擋反擊", "有機率格擋可格擋的攻擊，並嘗試施放絕招反擊。", {"格擋並嘗試施放絕招反擊", "格擋反擊機率"}},
    ChessTermDefinition{ChessTermCategory::Damage, "武功傷害", "普攻與絕招直接命中的傷害。武功增傷不會提高返還傷害、中毒或流血傷害。"},
    ChessTermDefinition{ChessTermCategory::Benefit, "必中", "略過閃避與格擋判定。無敵與護盾仍可保護目標。"},
    ChessTermDefinition{ChessTermCategory::Damage, "純粹傷害", "略過固定防禦扣減的效果傷害，仍受百分比減傷與護盾影響。"},
    ChessTermDefinition{ChessTermCategory::Benefit, "護盾", "優先吸收傷害，剩餘傷害由生命承受。"},
    ChessTermDefinition{ChessTermCategory::Benefit, "狀態護盾", "可抵銷負面效果的持續時間。無時限的負面效果每次需約 0.83 秒額度才能抵擋；額度不足時會耗盡，效果仍會生效。"},
    ChessTermDefinition{ChessTermCategory::Benefit, "控制護盾", "消耗護盾額度，抵銷新受到的眩暈與冰封時間。"},
    ChessTermDefinition{ChessTermCategory::Benefit, "吸血", "依目標實際損失的生命回復自身。遭護盾吸收的部分不計入。"},
    ChessTermDefinition{ChessTermCategory::Mechanic, "貫穿", "命中後繼續飛行，可擊中後方敵人。"},
    ChessTermDefinition{ChessTermCategory::Mechanic, "清除彈道", "移除招式範圍內符合條件的敵方彈道。", {"清除敵方彈道"}},
    ChessTermDefinition{ChessTermCategory::Damage, "處決傷害", "觸發時扣盡目標剩餘生命，略過護盾、傷害抵擋與無敵。", {"處決"}},
    ChessTermDefinition{ChessTermCategory::Damage, "打擊傷害", "包含普攻、絕招、劍氣追擊與返還傷害。中毒、流血與火區傷害另計。"},
    ChessTermDefinition{ChessTermCategory::Damage, "中毒傷害", "中毒後定期發作的傷害。威力與次數依施毒效果而定。"},
    ChessTermDefinition{ChessTermCategory::Damage, "流血傷害", "流血時定期扣血，仍受減傷與護盾影響。"},
    ChessTermDefinition{ChessTermCategory::Damage, "效果傷害", "由附加效果另行結算，例如火焰刀法留下的火區。"},
    ChessTermDefinition{ChessTermCategory::Benefit, "近戰護身", meleeGuardDescription},
    ChessTermDefinition{ChessTermCategory::Damage, "持續傷害", "中毒傷害與流血傷害的統稱。通常按固定間隔結算，也有招式能使中毒提前發作。"},
    ChessTermDefinition{ChessTermCategory::Mechanic, "殘影", "出手時一同發出的額外攻擊，沿用原招式的特效。命中時不觸發攻擊者的追加效果。"},
    ChessTermDefinition{ChessTermCategory::Benefit, "控制抗性", "按比例縮短新受到的眩暈與冰封時間。"},
    ChessTermDefinition{ChessTermCategory::Debuff, "眩暈", "無法自行移動或開始出招，出招間隔暫停計時。受擊與招式造成的眩暈共用同一段時間。"},
    ChessTermDefinition{ChessTermCategory::Debuff, "冰封", "行動限制同眩暈，兩者分開計時。回復生命時立即解凍。"},
    ChessTermDefinition{ChessTermCategory::Debuff, "內傷", injuryDescription},
    ChessTermDefinition{ChessTermCategory::Mechanic, "出招間隔", "從開始出招到能再次出招所需的時間，由攻速決定。"},
    ChessTermDefinition{ChessTermCategory::Benefit, "立即準備下次出招", "免去本次出招間隔剩餘的等待時間。已起手的招式照常發出，攻速不變。"},
    ChessTermDefinition{ChessTermCategory::Benefit, "格擋", blockDescription, {"格擋率"}},
    ChessTermDefinition{ChessTermCategory::Benefit, "閃避", dodgeDescription, {"閃避率"}},
    ChessTermDefinition{ChessTermCategory::Mechanic, "攻速", "每秒出招次數，普攻與絕招共用。輕功與對應兵器熟練度各每 25 點增加 0.10 次/秒。"},
    ChessTermDefinition{ChessTermCategory::Mechanic, "兵器熟練度", "拳掌、御劍、耍刀、奇門統稱。一方面提升對應類別武學的攻速，另一方面在施放或承受同類武學時比較雙方數值，每差 4 點增減 1% 傷害（上限 ±15%）。"},
    ChessTermDefinition{ChessTermCategory::Mechanic, "主擊", "普攻或絕招直接打中的每一擊。一箭貫穿三人，三人都算。連鎖每跳也算。追加攻擊、額外彈射和濺射不算。"},
    ChessTermDefinition{ChessTermCategory::Mechanic, "機率", "威力低於100%時，命中效果的機率按比例降低。威力減半，100%機率也降至50%。必定觸發的效果不受影響。"},
    ChessTermDefinition{ChessTermCategory::Mechanic, "專屬效果",
        "武器或防具為指定角色提供的戰鬥加成或羈絆資格。"},
    ChessTermDefinition{ChessTermCategory::Mechanic, "滑步",
        "近戰與環形先切入再後撤。遠程、扇形與連鎖出招後，最近敵人在射程的65%內時後撤，較遠但仍在射程內時側滑。自動絕招不滑步。"},
    ChessTermDefinition{ChessTermCategory::Mechanic, "閃擊",
        "瞬移至敵人身旁出招，交替鎖定隨機敵人與最大生命、防禦綜合最低的敵人。"},
    ChessTermDefinition{ChessTermCategory::Mechanic, "回風", returnWindDescription},
    ChessTermDefinition{ChessTermCategory::Benefit, "易筋鍛骨", boneTrainingDescription},
    ChessTermDefinition{ChessTermCategory::Benefit, "飛絮勁",
        "減免自身受到的武功傷害。被主擊命中時，使出招者受1層內傷。每招只觸發一次，命中多名上卷成員時分別計算。"},
    ChessTermDefinition{ChessTermCategory::Benefit, "九陰療傷篇", nineYinHealingDescription},
    ChessTermDefinition{ChessTermCategory::Mechanic, "移魂大法",
        "絕招主擊命中原目標前，對方須已有內傷。波及的敵人不會眩暈。所有九陰傳人共用該目標的冷卻時間，即使控制護盾擋下也會進入冷卻。"},
    ChessTermDefinition{ChessTermCategory::Benefit, "雙卷合璧",
        "上卷與下卷同時生效。再次施放絕招會刷新合璧時間，不會延後換卷。"},
};
static_assert(chessGlossary.size() == static_cast<std::size_t>(ChessTerm::Count));

inline const ChessTermDefinition& chessTermDefinition(ChessTerm term)
{
    return chessGlossary[static_cast<std::size_t>(term)];
}

inline constexpr ChessTerm chessDamageTerm(BattleDamageKind kind)
{
    switch (kind)
    {
    case BattleDamageKind::Physical:
    case BattleDamageKind::Skill: return ChessTerm::PhysicalDamage;
    case BattleDamageKind::Pure: return ChessTerm::PureDamage;
    case BattleDamageKind::Poison: return ChessTerm::PoisonDamage;
    case BattleDamageKind::Bleed: return ChessTerm::BleedDamage;
    case BattleDamageKind::Effect: return ChessTerm::EffectDamage;
    case BattleDamageKind::Execute: return ChessTerm::ExecuteDamage;
    }
    std::unreachable();
}

inline std::string_view chessDamageChannelLabel(DamageChannel channel)
{
    switch (channel)
    {
    case DamageChannel::Strike: return chessTermDefinition(ChessTerm::PhysicalDamage).label;
    case DamageChannel::Dot: return chessTermDefinition(ChessTerm::DamageOverTime).label;
    case DamageChannel::Effect: return chessTermDefinition(ChessTerm::EffectDamage).label;
    case DamageChannel::All: return "全部傷害";
    }
    std::unreachable();
}

struct ChessDurationLink
{
    int frames{};
    bool operator==(const ChessDurationLink&) const = default;
};

using ChessGlossaryTopic = std::variant<ChessTerm, ChessDurationLink>;

struct ChessTermSpan
{
    ChessGlossaryTopic topic{};
    std::size_t start{};
    std::size_t end{};
};

struct ChessAnnotatedText
{
    std::string text;
    std::vector<ChessTermSpan> terms;
};

// Prefer the longest matching term at a given offset (e.g., compound terms over shorter prefixes).
inline std::vector<ChessTermSpan> chessEffectTerms(std::string_view text)
{
    std::vector<ChessTermSpan> terms;
    for (std::size_t cursor = 0; cursor < text.size();)
    {
        ChessTermSpan next{ .start = text.size(), .end = text.size() };
        for (std::size_t index = 0; index < chessGlossary.size(); ++index)
        {
            const auto& entry = chessGlossary[index];
            // Hit chances are linked explicitly by the effect that rolls them.
            if (static_cast<ChessTerm>(index) == ChessTerm::Chance) continue;
            for (const auto name : {entry.label, entry.alternates[0], entry.alternates[1]})
            {
                if (name.empty()) continue;
                const auto start = text.find(name, cursor);
                if (start < next.start || (start == next.start && start < text.size() &&
                        name.size() > next.end - next.start))
                    next = {static_cast<ChessTerm>(index), start, start + name.size()};
            }
        }
        if (next.start == text.size()) break;
        terms.push_back(next);
        cursor = next.end;
    }
    return terms;
}

inline void appendChessDuration(ChessAnnotatedText& annotated, int frames, bool fixed2 = false)
{
    const auto start = annotated.text.size();
    annotated.text += fixed2 ? BattleTerms::formatBattleSecondsFixed2(frames) : BattleTerms::formatBattleSeconds(frames);
    annotated.terms.push_back({ChessDurationLink{frames}, start, annotated.text.size()});
}

inline void annotateChessGlossaryTerms(ChessAnnotatedText& annotated)
{
    const auto terms = chessEffectTerms(annotated.text);
    annotated.terms.insert(annotated.terms.end(), terms.begin(), terms.end());
    std::ranges::sort(annotated.terms, {}, &ChessTermSpan::start);
}
}

#endif // KYS_SRC_CHESS_GLOSSARY_H
