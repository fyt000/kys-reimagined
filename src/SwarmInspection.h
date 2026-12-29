#pragma once

#include "ChessUiStyle.h"
#include "SwarmBuild.h"
#include "UiScreen.h"

namespace KysChess { class ChessGameContent; }
namespace KysChess::Swarm
{
class Combat;

class InspectionPage : public UiScreen<>
{
public:
    InspectionPage();

protected:
    bool previewReady();
    void drawTopmostOverlay() override;

private:
    std::optional<UiPoint> openingPointer_;
};

enum class Section { Arts, Manuals, Relics };
struct Selection
{
    Section section{};
    int key = -1;
    bool operator==(const Selection&) const = default;
};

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
Art pairedArt(Manual manual);
bool canStudy(Gift gift);
UiTask<> inspectRecipe(UiFlow ui, const ChessGameContent& content, Art art, int mastery, bool hidden);
UiTask<> inspectKit(UiFlow ui, const ChessGameContent& content, const Combat& fight, Selection selection);
UiTask<> previewChoice(UiFlow ui, const ChessGameContent& content, const Combat& fight, Choice choice);
} // namespace KysChess::Swarm
