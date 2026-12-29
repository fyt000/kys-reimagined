#pragma once

#include "ChessSelectionImage.h"
#include "ChessUiStyle.h"
#include "SwarmBuild.h"
#include "UiScreen.h"

namespace KysChess::Swarm
{
class Catalog;
class Combat;

// Ignore a stationary pointer inherited from the previous screen.
class PreviewGuard
{
public:
    bool ready(bool keyboardFocus);

private:
    std::optional<UiPoint> openingPointer_ = PointerInput::instance().logicalPointerUiPosition();
};

class InspectionPage : public UiScreen<>
{
public:
    InspectionPage();

protected:
    bool previewReady() { return preview_.ready(usesKeyboardFocus()); }
    void drawTopmostOverlay() override;

private:
    PreviewGuard preview_;
};

enum class Section { Arts, InnerSkills, Relics };
struct Selection
{
    Section section{};
    int key = -1;
    bool operator==(const Selection&) const = default;
};

struct KitEntry
{
    Selection selection;
    ChessSelectionImage image;
    std::string name;
    std::string description;
    int rank{};
    int limit{};
};

std::vector<KitEntry> kitEntries(const Catalog& content, const Build& build, Section section);

struct SectionInfo
{
    const char* name;
    ChessUiStyle::Icon icon;
    Color tint;
    int count;
    int limit;
    const char* hint;
};

SectionInfo sectionInfo(const Build& build, Section section);
ChessUiStyle::Icon formIcon(Art art, Form form);
std::string unlockHint(Requirement need);
void drawArtMetrics(const Build& current, const Build& projected, Art art, UiRect area);
bool canStudy(Gift gift);
UiTask<> inspectRecipe(UiFlow ui, const Catalog& content, Art art, int mastery, bool hidden, Studies studies,
    Hero hero = Hero::Count);
UiTask<> inspectKit(UiFlow ui, const Combat& fight, Selection selection);
UiTask<> previewChoice(UiFlow ui, const Combat& fight, Choice choice);
} // namespace KysChess::Swarm
