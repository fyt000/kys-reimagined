#pragma once

#include "ChessCharacterPresentation.h"
#include "ChessProtagonist.h"
#include "ChessRewardLineupModel.h"
#include "ChessSelectionLayout.h"
#include "ChessTalentUi.h"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace KysChess
{

struct ChessSelectionImage
{
    std::string group;
    int id = -1;
};

inline ChessSelectionImage chessSelectionIcon(ChessUiStyle::Icon icon)
{
    return { "chess-preparation", ChessUiStyle::iconId(icon) };
}

struct ChessOverviewCells
{
    ChessSelectionImage image;
    std::string value;
    Color valueColor = ChessUiStyle::muted;
    int comboId = -1;
};

struct ChessOverviewTier
{
    enum class Kind { Current, Next, Locked, History, Replaced };
    Kind kind;
    std::string status;
    std::vector<PanelTextSourceRow> effects;
};

struct ChessOverviewRow
{
    std::string text;
    Color color = ChessUiStyle::ink;
    bool heading{ };
    std::function<ChessCharacterPresentation()> inspect;
    std::optional<std::vector<ChessCharacterEntry>> synergies;
    PanelTextSourceRow detail;
    std::optional<ChessOverviewCells> cells;
    std::optional<ChessOverviewTier> tier;
};

struct ChessOverviewColumn
{
    int width{ };
    std::vector<ChessOverviewRow> rows;
    int replacedCount{};
    bool showReplaced{};

    std::span<const ChessOverviewRow> visibleRows() const
    {
        return std::span(rows).first(rows.size() - (showReplaced ? 0 : replacedCount));
    }
};

// Alternatives on one catalogue card share its portrait and inspector.
struct ChessSelectionOption
{
    int key{};
    int choiceId{};
    std::string label;
    std::string tooltip;
    std::function<ChessCharacterPresentation(ChessSessionState&)> project;
};

struct ChessSelectionItem
{
    std::string title;
    std::string subtitle;
    std::string badge;
    ChessSelectionImage image;
    Color accent = ChessUiStyle::gold;
    std::string category;
    std::vector<std::pair<std::string, std::string>> facts;
    std::string summary;
    std::vector<int> memberHeads;
    std::optional<ChessCharacterPresentation> character;
    std::optional<ChessTalentTable> talent;
    std::vector<ChessOverviewColumn> overview;
    ChessComboBrowseData comboSource;
    std::function<void(ChessSelectionItem&)> loadOverview;
    std::vector<PanelTextSourceRow> effectRows;
    bool expandEffectRows{};
    std::function<void(UiRect)> drawDetails;
    int comboId = -1;
    bool actionEnabled = true;
    std::string actionLabel;
    std::string secondaryActionLabel;
    Color subtitleColor = ChessUiStyle::muted;
    std::string key;
    int choiceId = -1; // Defaults to the card's unfiltered index.
    bool allowFavorite{};
    std::optional<ChessUiStyle::Icon> badgeIcon;
    std::string optionLabel;
    std::string optionNote;
    std::vector<ChessSelectionOption> options;

    void prepareOverview() { if (auto load = std::exchange(loadOverview, {})) load(*this); }
};

struct ChessSelectionLineupPanel
{
    ChessRewardLineupContext context;
    int defaultDrawerTab{};
    const ChessGameSession* session{};
};

struct ChessSelectionHeaderTab
{
    std::string label;
    std::function<void()> choose;
    bool selected{};
    std::optional<ChessUiStyle::Icon> icon;
};

struct ChessSelection
{
    std::string title;
    std::vector<ChessSelectionItem> cards;
    ChessSelectionLayout layout = ChessSelectionLayout::Catalogue;
    std::string actionLabel = "選擇";
    std::string headerNote;
    std::vector<ChessLabeledValue> headerFacts;
    int initialItem{};
    bool browseOnly{}, shopMode{}, doubleClickConfirms{};
    std::string backLabel = "返回";
    std::optional<ChessConfirmation> backConfirmation;
    std::vector<ChessSelectionHeaderTab> headerTabs;
    std::function<void()> chooseSecondary;
    std::unique_ptr<ChessSessionState> favoriteLineup;
    std::vector<ChessComboBadge> headerSynergies;
    std::optional<ChessSelectionLineupPanel> lineup;
    std::string previewLabel;
    std::string inspectionBackLabel = "返回獎勵";
};

// Keep the displayed order and its stable reward IDs together, independent of the live queue.
struct ChessRewardMenu
{
    ChessSelection selection;
    ChessPendingReward pending;
    std::string alternate;
};

ChessRewardMenu chessRewardMenu(const ChessGameSession& session);
ChessSelection chessProtagonistLessonSelection(
    const ChessGameSession& session, std::span<const ChessProtagonistChoice> choices,
    bool ultimate, int focusTeacherInstanceId = -1);
ChessSelection chessRecordedLessonSelection(const ChessGameSession& session, std::string_view rewardId);
ChessSelection chessChallengeSelection(const ChessGameSession& session);
ChessSelection chessBanSelection(const ChessGameSession& session);
ChessSelection chessEquipmentSelection(const ChessGameSession& session, bool& visitShop);
ChessSelection chessLegendarySelection(const ChessGameSession& session);
ChessSelection chessEquipTargetSelection(const ChessGameSession& session, bool* unequip = nullptr);
ChessSelection chessLineupSelection(const ChessGameSession& session, const ChessRewardLineupContext& lineup,
    int tab, bool includeBench = true);
ChessCharacterPresentation chessLineupCharacter(const ChessGameSession& session, int id);
ChessSelectionItem chessRoleCard(const ChessGameContent& content, const ChessSessionState& state,
    int roleId, int star = 1, int instanceId = -1, ChessCharacterContext context = ChessCharacterContext::Catalogue);
ChessSelectionItem chessNeigongCard(const NeigongDef& neigong, bool obtained);
std::string chessRewardFeedback(const ChessGameContent& content, const ChessRewardOption& reward, const ChessActionResult& result);

} // namespace KysChess
