#ifndef KYS_SRC_CHESS_GLOSSARY_H
#define KYS_SRC_CHESS_GLOSSARY_H

#include "ChessBattleEffectTypes.h"
#include "ChessBattleTerms.h"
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
    Shield, StatusShield, StaggerShield, Lifesteal, Pierce, ClearProjectile, ExecuteDamage,
    PhysicalDamage, PoisonDamage, BleedDamage, EffectDamage, MeleeGuard, DamageOverTime, Afterimage, ControlResistance, Stun, Ice, Injury, ClearControl, AttackInterval, ReadyNext,
    Block, Dodge, AttackSpeed, WeaponProficiency,
    Count
};

struct ChessTermDefinition
{
    std::string_view label;
    std::string_view description;
    std::string_view alternate{};
};

inline const std::string meleeGuardDescription =
    "主擊扣除目標生命後，短時間內受到其他敵人的打擊傷害降低。每招限一次，再次觸發更新目標與時間。";

inline const std::string dodgeDescription = std::format(
    "讓來襲攻擊落空，避免該擊的傷害與命中效果。計入賭運重擲後，閃避率上限為{}%。",
    Battle::kBattleDodgeChanceCapPct);

inline const std::string blockDescription = std::format(
    "命中後判定，成功時抵銷該擊的傷害。已觸發的命中效果照常生效。計入賭運重擲後，格擋率上限為{}%。",
    Battle::kBattleBlockChanceCapPct);

inline const std::array chessGlossary{
    ChessTermDefinition{"武功傷害返還", "受到普攻或絕招時，按武功傷害的一定比例反傷。返還的傷害屬於打擊傷害。"},
    ChessTermDefinition{"彈道回擊", "受符合條件的彈道命中時，向攻擊者發出回擊彈道。來襲命中照常結算。", "回擊彈道"},
    ChessTermDefinition{"格擋反擊", "有機率格擋可格擋的攻擊，並嘗試施放絕招反擊。", "格擋並嘗試施放絕招反擊"},
    ChessTermDefinition{"武功傷害", "普攻與絕招直接命中的傷害。武功增傷不會提高返還傷害、中毒或流血傷害。"},
    ChessTermDefinition{"必中", "略過閃避與格擋判定。無敵與護盾仍可保護目標。"},
    ChessTermDefinition{"純粹傷害", "略過固定防禦扣減的效果傷害，仍受百分比減傷與護盾影響。"},
    ChessTermDefinition{"護盾", "優先吸收傷害，剩餘傷害由生命承受。"},
    ChessTermDefinition{"狀態護盾", "可抵銷負面效果的持續時間。無時限的負面效果每次需約 0.83 秒額度才能抵擋；額度不足時會耗盡，效果仍會生效。"},
    ChessTermDefinition{"控制護盾", "消耗護盾額度，抵銷新受到的眩暈與冰封時間。"},
    ChessTermDefinition{"吸血", "依目標實際損失的生命回復自身。遭護盾吸收的部分不計入。"},
    ChessTermDefinition{"貫穿", "命中後繼續飛行，可擊中後方敵人。"},
    ChessTermDefinition{"清除彈道", "移除招式範圍內符合條件的敵方彈道。", "清除敵方彈道"},
    ChessTermDefinition{"處決傷害", "觸發時扣盡目標剩餘生命，略過護盾、傷害抵擋與無敵。", "處決"},
    ChessTermDefinition{"打擊傷害", "包含普攻、絕招、劍氣追擊與返還傷害。中毒、流血與火區傷害另計。"},
    ChessTermDefinition{"中毒傷害", "中毒後定期發作的傷害。威力與次數依施毒效果而定。"},
    ChessTermDefinition{"流血傷害", "流血時定期扣血，仍受減傷與護盾影響。"},
    ChessTermDefinition{"效果傷害", "由附加效果另行結算，例如火焰刀法留下的火區。"},
    ChessTermDefinition{"近戰護身", meleeGuardDescription},
    ChessTermDefinition{"持續傷害", "中毒傷害與流血傷害的統稱。通常按固定間隔結算，也有招式能使中毒提前發作。"},
    ChessTermDefinition{"殘影", "出手時一同發出的額外攻擊，沿用原招式的特效。命中時不觸發攻擊者的追加效果。"},
    ChessTermDefinition{"控制抗性", "按比例縮短新受到的眩暈與冰封時間。"},
    ChessTermDefinition{"眩暈", "無法自行移動或開始出招，出招間隔暫停計時。受擊與招式造成的眩暈共用同一段時間。"},
    ChessTermDefinition{"冰封", "無法自行移動或開始出招，出招間隔暫停計時。已起手的招式照常發出。實際回復生命時立即解凍，提前解凍不散發寒氣。"},
    ChessTermDefinition{"內傷", "下次普攻或絕招發出後，按該招威力受到一次反噬傷害。可淨化，不能疊加。"},
    ChessTermDefinition{"解除控制", "解除眩暈與冰封。", "解除全隊的控制效果"},
    ChessTermDefinition{"出招間隔", "從開始出招到能再次出招所需的時間，由攻速決定。"},
    ChessTermDefinition{"立即準備下次出招", "免去本次出招間隔剩餘的等待時間。已起手的招式照常發出，攻速不變。"},
    ChessTermDefinition{"格擋", blockDescription, "格擋率"},
    ChessTermDefinition{"閃避", dodgeDescription, "閃避率"},
    ChessTermDefinition{"攻速", "每秒出招次數，普攻與絕招共用。輕功與對應兵器熟練度各每 25 點增加 0.10 次/秒。"},
    ChessTermDefinition{"兵器熟練度", "拳掌、御劍、耍刀、奇門統稱。一方面提升對應類別武學的攻速，另一方面在施放或承受同類武學時比較雙方數值，每差 4 點增減 1% 傷害（上限 ±15%）。"},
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
            for (const auto name : {entry.label, entry.alternate})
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
