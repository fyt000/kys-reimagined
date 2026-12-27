#pragma once

#include <array>
#include <compare>
#include <string>
#include <vector>

namespace KysChess
{
class ChessGameContent;
struct ChessSessionState;
struct ChessSemanticEvent;

struct ChessLesson
{
    int teacherRoleId = -1;
    int magicId = -1;
    int comboId = -1;
    auto operator<=>(const ChessLesson&) const = default;
};

struct ChessProtagonist
{
    static constexpr int roleId = 0;
    static constexpr std::array disciplines{17, 18, 19, 20};
    static constexpr int soloComboId = 23;
    static constexpr auto challenge = "五絕論劍";

    int disciplineId = -1;
    ChessLesson normal;
    ChessLesson ultimate;
    // With no teacher, the ultimate slot can carry 野球拳's optional synergy alone.
    bool soloEnabled() const { return ultimate.teacherRoleId < 0 && ultimate.comboId == soloComboId; }
    bool canToggleSolo(int star) const
    {
        return star == 3 && ultimate.teacherRoleId < 0 && normal.comboId != soloComboId;
    }
    const char* soloActionId() const { return soloEnabled() ? "solo:off" : "solo:on"; }
    bool valid(const ChessGameContent& content, int star) const;
    auto operator<=>(const ChessProtagonist&) const = default;
};

inline std::array<int, 3> chessLearnedCombos(const auto& piece)
{
    if (!piece.protagonist) return {-1, -1, -1};
    const auto& hero = *piece.protagonist;
    return {hero.disciplineId, piece.star >= 2 ? hero.normal.comboId : -1,
        piece.star >= 3 ? hero.ultimate.comboId : -1};
}

inline int chessGrowthWins(const auto& piece)
{
    return piece.protagonist ? 2 * piece.fightsWon : piece.fightsWon;
}

struct ChessProtagonistChoice
{
    std::string id;
    int comboId = -1;
    int teacherInstanceId = -1;
    int magicId = -1;
    bool ultimate{};

    bool isSoloToggle() const { return ultimate && teacherInstanceId < 0; }
    std::string label(const ChessSessionState& state, const ChessGameContent& content) const;
};

std::vector<ChessProtagonistChoice> chessProtagonistChoices(
    const ChessSessionState& state, const ChessGameContent& content);
void applyChessProtagonistChoice(ChessSessionState& state, const ChessGameContent& content,
    const std::string& id, std::vector<ChessSemanticEvent>& events);
bool validChessProtagonist(const ChessSessionState& state, const ChessGameContent& content);
std::vector<int> chessProtagonistCompanionRoleIds(const ChessSessionState& state, const ChessGameContent& content);
void promoteChessProtagonist(ChessSessionState& state, const ChessGameContent& content,
    std::vector<ChessSemanticEvent>& events);
}
