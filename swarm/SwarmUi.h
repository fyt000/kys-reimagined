#pragma once

#include "ChessSelectionImage.h"
#include "ChessUiStyle.h"
#include "SwarmGame.h"

class Widget;
class UiRegion;
namespace KysChess { enum class PanelTextTone; }

namespace KysChess::Swarm
{
std::string duration(int seconds);
struct OutcomeStyle
{
    const char* title;
    Color accent;
    Color wash;
};
inline OutcomeStyle outcomeStyle(Outcome result)
{
    if (result == Outcome::Victory) return {"破卷歸來", {146, 246, 188, 255}, {5, 68, 49, 164}};
    if (result == Outcome::Defeat) return {"夢斷江湖", {255, 150, 129, 255}, {85, 13, 22, 164}};
    return {"暫別江湖", ChessUiStyle::ink, {10, 15, 18, 156}};
}
inline ChessSelectionImage skillImage(const ChessMagicDefinition& skill) { return {"chess-magic-icons", skill.IconID}; }
inline ChessSelectionImage itemImage(const ChessItemDefinition& item) { return {"item", item.iconId}; }
inline void drawImage(std::string_view group, int id, UiRect box, std::optional<Color> tint = {})
{
    UIRenderer::getInstance()->drawAsset(group, id, box, false, tint, ChessUiStyle::Spacing::controlCorner);
}
inline void drawImage(const ChessSelectionImage& image, UiRect box) { drawImage(image.group, image.id, box); }
struct BuildStat
{
    ChessUiStyle::Icon icon;
    const char* name;
    std::string value;
    const char* hint;
    float benefit; // Higher is better, including a shorter dash cooldown.
};
std::array<BuildStat, 16> buildStats(const Build& build, std::optional<int> hp = {});
std::string relicEffect(const RelicInfo& relic);
std::string gearName(const Catalog& content, Piece piece);
std::string gearValue(Piece piece);
std::string gearEffect(Piece piece);
std::string pairingTitle(Gear gear, bool active);
void rankMarks(int x, int y, int rank);
PanelTextTone gradeTone(int grade);
Color gradeTint(int grade);
std::string setBonus(Suit suit, int pieces);
const char* siteName(Source source);
struct SiteStyle
{
    ChessUiStyle::Icon icon;
    Color tint;
    const char* hint;
};
const SiteStyle& siteStyle(Source source);
const char* weatherName(Weather sky);
const char* secretHint(const Combat& fight);
const char* artifactHint(const Game& game);
inline bool inspecting(ChessUiStyle::ControlState state) { return state.hovered || state.focused; }
void preview(UiRect anchor, std::string title, std::string body, Color color = ChessUiStyle::gold,
    std::string note = {});
void siteBadge(Source source, UiRect box, bool selected = false);
void heading(UiPoint point, Pointf direction, int size, Color color);
void previewSite(const Landmark& site, UiRect anchor, Pointf player);
int distanceTo(Pointf site, Pointf player);
void alignRight(const std::string& text, int size, int right, int y, Color tint);
void centered(const std::string& text, int size, UiRect frame, Color color);
void meter(UiRect frame, float fraction, Color color);
void cardFill(UiRect frame, Color color = ChessUiStyle::panelFill);
void outline(UiRect frame, Color color, int radius = ChessUiStyle::Spacing::controlCorner);
void symbol(ChessUiStyle::Icon icon, UiRect frame, Color color = ChessUiStyle::gold);
void inspectionSurface(UiRect frame);
void stageStrip(Stage stage, UiRect box);
UiRegion* addHint(Widget& owner, UiRect box, std::string title, std::string text, Color tint, std::string note = {});
void previewArt(UiRect anchor, const Combat& fight, Art art);
void addLoadout(Widget& owner, const Combat& fight, UiRect frame);
void drawControls(UiRect frame);
} // namespace KysChess::Swarm
