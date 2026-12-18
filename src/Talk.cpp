#include "Talk.h"
#include "ChessUiStyle.h"
#include "UiRegion.h"

Talk::Talk(const std::string& text, int headId) :
    UiScreen(UiLayer::Overlay),
    lines_(KysChess::wrapDisplayText(text, 40, true, KysChess::DisplayTextWrapping::Prose)),
    headId_(headId)
{
    addChild<UiCanvasRegion>();
    onClick([this] {
        Engine::getInstance()->gamepads.pauseMovement(200);
        first_ += linesPerPage;
        if (first_ >= lines_.size()) complete();
    });
    onBack(resultAction());
}

void Talk::draw()
{
    using namespace KysChess::ChessUiStyle;
    asset("head", headId_, {84, 65, 150, 150}, true);
    UIRenderer::getInstance()->fillColor({0, 0, 0, 160}, 250, 65, 530, 150);
    for (int i = first_; i < std::min(first_ + linesPerPage, int(lines_.size())); ++i)
        Font::getInstance()->draw(lines_[i], 24, 275, 75 + 34 * (i - first_), {255, 255, 255, 255});
}
