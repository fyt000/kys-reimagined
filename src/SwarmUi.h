#pragma once

#include "ChessUiStyle.h"
#include "SwarmGame.h"

class Widget;
class UiRegion;
namespace KysChess { class ChessGameContent; }

namespace KysChess::Swarm
{
std::string duration(int seconds);
const std::string& artName(const ChessGameContent& content, Art art);
const std::string& itemName(const ChessGameContent& content, int item);
std::string gearName(const ChessGameContent& content, Piece piece);
std::string gearEffect(Piece piece);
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
inline bool inspecting(ChessUiStyle::ControlState state) { return state.hovered || state.focused; }
void preview(UiRect anchor, std::string title, std::string body, Color color = ChessUiStyle::gold,
    std::string note = {});
void siteBadge(Source source, UiRect box, bool selected = false);
void heading(UiPoint point, Pointf direction, int size, Color color);
void previewSite(const Landmark& site, UiRect anchor, Pointf player);
int distanceTo(Pointf site, Pointf player);
void centered(const std::string& text, int size, UiRect frame, Color color);
void meter(UiRect frame, float fraction, Color color);
void outline(UiRect frame, Color color, int radius = 4);
void symbol(ChessUiStyle::Icon icon, UiRect frame, Color color = ChessUiStyle::gold);
void inspectionSurface(UiRect frame);
void stageStrip(Stage stage, UiRect box);
UiRegion* addHint(Widget& owner, UiRect box, std::string title, std::string text, Color tint, std::string note = {});
void previewArt(UiRect anchor, const ChessGameContent& content, const Combat& fight, Art art);
void addLoadout(Widget& owner, const ChessGameContent& content, const Combat& fight, UiRect frame);
void drawControls(UiRect frame);
} // namespace KysChess::Swarm
