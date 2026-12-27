#include "ChessProtagonist.h"

#include "ChessCombo.h"
#include "ChessGameContent.h"
#include "ChessMagicDefinition.h"
#include "ChessManagementRules.h"
#include "ChessRoleDefinition.h"

#include <algorithm>
#include <cassert>
#include <format>

namespace KysChess
{
namespace
{
auto& protagonistPiece(auto& state)
{
    const auto found = std::ranges::find_if(state.roster, [](const auto& entry) {
        return entry.second.protagonist.has_value();
    });
    assert(found != state.roster.end());
    return found->second;
}

std::vector<int> lessonCombos(const ChessGameContent& content, int roleId, int otherComboId)
{
    std::vector<int> choices;
    for (const auto& combo : content.combos())
    {
        if (!combo.isNpcOnly && combo.id != otherComboId
            && !std::ranges::contains(content.balance().protagonist().disciplines, combo.id)
            && std::ranges::contains(combo.memberRoleIds, roleId))
            choices.push_back(combo.id);
    }
    // A teacher with no remaining synergy can still teach the move.
    if (choices.empty()) choices.push_back(-1);
    return choices;
}

bool validLesson(const ChessGameContent& content, const ChessLesson& lesson, bool ultimate, int otherComboId)
{
    if (lesson.teacherRoleId == -1) return lesson == ChessLesson{};
    if (!std::ranges::contains(content.poolRoleIds(), lesson.teacherRoleId)) return false;
    const auto& role = *content.role(lesson.teacherRoleId);
    const bool knowsMagic = std::ranges::any_of(std::array{2, 3}, [&](int star) {
        const auto slots = content.roleCastSlots(role, star, role.Cost);
        return slots && (ultimate ? slots->ultimate : slots->normal).first->ID == lesson.magicId;
    });
    return knowsMagic && std::ranges::contains(lessonCombos(content, role.ID, otherComboId), lesson.comboId);
}
}

bool ChessProtagonist::canToggleSolo(const ChessGameContent& content, int star) const
{
    return star == 3 && ultimate.teacherRoleId < 0 && normal.comboId != content.balance().protagonist().soloComboId;
}

bool ChessProtagonist::valid(const ChessGameContent& content, int star) const
{
    const auto& rules = content.balance().protagonist();
    const bool solo = soloEnabled();
    return (disciplineId == -1 || std::ranges::contains(rules.disciplines, disciplineId))
        && validLesson(content, normal, false, solo ? -1 : ultimate.comboId)
        && (solo ? canToggleSolo(content, star) && ultimate == ChessLesson{.comboId = rules.soloComboId}
                 : validLesson(content, ultimate, true, normal.comboId));
}

std::string ChessProtagonistChoice::label(const ChessSessionState& state, const ChessGameContent& content) const
{
    if (isSoloToggle()) return comboId < 0 ? "野球拳 · 關閉獨行" : "野球拳 · 開啟獨行";
    const auto combo = std::ranges::find(content.combos(), comboId, &ComboDef::id);
    if (teacherInstanceId < 0) return std::format("選定本門 · {}", combo->name);
    const auto& teacher = state.roster.at(teacherInstanceId);
    return std::format("{} · {}傳授{} · {}", ultimate ? "絕招" : "普攻",
        content.role(teacher.roleId)->Name, content.magic(magicId)->Name,
        comboId < 0 ? "無新羈絆" : std::format("{}（{}星生效）", combo->name, ultimate ? "三" : "二"));
}

std::vector<ChessProtagonistChoice> chessProtagonistChoices(
    const ChessSessionState& state, const ChessGameContent& content)
{
    std::vector<ChessProtagonistChoice> choices;
    const auto& protagonist = protagonistPiece(state);
    const auto& hero = *protagonist.protagonist;
    const auto& rules = content.balance().protagonist();
    if (hero.canToggleSolo(content, protagonist.star))
        choices.push_back({.id = hero.soloActionId(), .comboId = hero.soloEnabled() ? -1 : rules.soloComboId,
            .ultimate = true});
    if (hero.disciplineId < 0)
    {
        for (const int id : rules.disciplines)
            choices.push_back({std::format("discipline:{}", id), id});
    }
    for (const auto& [id, piece] : state.roster)
    {
        if (piece.protagonist || piece.star < 2) continue;
        const auto& role = *content.role(piece.roleId);
        const auto slots = content.roleCastSlots(role, piece.star, role.Cost);
        if (!slots) continue;
        for (const bool ultimate : {false, true})
        {
            if ((ultimate ? hero.ultimate : hero.normal).teacherRoleId >= 0) continue;
            const int magicId = (ultimate ? slots->ultimate : slots->normal).first->ID;
            const auto prefix = std::format("learn:{}:{}", ultimate ? "ultimate" : "normal", id);
            // The toggle never limits which synergy a normal attack can inherit.
            const int otherCombo = ultimate ? hero.normal.comboId : hero.soloEnabled() ? -1 : hero.ultimate.comboId;
            for (const int combo : lessonCombos(content, role.ID, otherCombo))
            {
                const auto key = combo < 0 ? prefix : std::format("{}:{}", prefix, combo);
                choices.push_back({key, combo, id, magicId, ultimate});
            }
        }
    }
    return choices;
}

void applyChessProtagonistChoice(ChessSessionState& state, const ChessGameContent& content,
    const std::string& id, std::vector<ChessSemanticEvent>& events)
{
    const auto choices = chessProtagonistChoices(state, content);
    const auto choice = std::ranges::find(choices, id, &ChessProtagonistChoice::id);
    assert(choice != choices.end());
    auto& piece = protagonistPiece(state);
    auto& hero = *piece.protagonist;
    if (choice->isSoloToggle())
        hero.ultimate.comboId = choice->comboId;
    else if (choice->teacherInstanceId < 0)
        hero.disciplineId = choice->comboId;
    else
    {
        auto& lesson = choice->ultimate ? hero.ultimate : hero.normal;
        lesson = {state.roster.at(choice->teacherInstanceId).roleId, choice->magicId, choice->comboId};
        if (hero.soloEnabled() && hero.normal.comboId == hero.ultimate.comboId)
            hero.ultimate = {};
    }
    events.push_back({ChessSemanticEventType::RewardChosen, piece.instanceId, choice->teacherInstanceId,
        choice->comboId, id});
}

bool validChessProtagonist(const ChessSessionState& state, const ChessGameContent& content)
{
    const auto& balance = content.balance();
    const int heroId = balance.allowsTalent(ChessTalentId::Protagonist) ? balance.protagonist().protagonistRoleId : -1;
    int count = 0;
    for (const auto& [id, piece] : state.roster)
    {
        if (piece.protagonist.has_value() != (piece.roleId == heroId)) return false;
        if (!piece.protagonist) continue;
        ++count;
        const auto& hero = *piece.protagonist;
        if ((piece.star == 1) != (state.fight < 3)
            || (piece.star == 3 && (hero.disciplineId < 0
                || !state.completedChallengeNames.contains(ChessProtagonist::challenge)))
            || !hero.valid(content, piece.star)) return false;
    }
    return count == (state.talent == ChessTalentId::Protagonist ? 1 : 0);
}

std::vector<int> chessProtagonistCompanionRoleIds(const ChessSessionState& state, const ChessGameContent& content)
{
    const auto& hero = *protagonistPiece(state).protagonist;
    if (hero.disciplineId < 0) return {};
    const auto combo = std::ranges::find(content.combos(), hero.disciplineId, &ComboDef::id);
    assert(combo != content.combos().end());
    std::vector<int> companions;
    for (const auto& [id, piece] : state.roster)
        if (piece.deployed && !piece.protagonist && std::ranges::contains(combo->memberRoleIds, piece.roleId)
            && !std::ranges::contains(companions, piece.roleId))
            companions.push_back(piece.roleId);
    return companions;
}

void promoteChessProtagonist(ChessSessionState& state, const ChessGameContent& content,
    std::vector<ChessSemanticEvent>& events)
{
    if (state.talent != ChessTalentId::Protagonist) return;
    const auto& piece = protagonistPiece(state);
    const auto& battle = *state.preparedBattle;
    if (battle.kind == PreparedChessBattleKind::Campaign && state.fight == 3)
        ChessManagementRules::upgradePiece(state, content, piece.instanceId, 2, events);
    if (battle.kind == PreparedChessBattleKind::Challenge && battle.stableBattleId == ChessProtagonist::challenge
        && piece.deployed && piece.star == 2 && chessProtagonistCompanionRoleIds(state, content).size() >= 2)
        ChessManagementRules::upgradePiece(state, content, piece.instanceId, 3, events);
}
}
