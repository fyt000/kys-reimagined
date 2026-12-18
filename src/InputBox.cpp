#include "InputBox.h"
#include "Button.h"
#include "UIRenderer.h"

using namespace KysChess::ChessUiStyle;

InputBox::InputBox(std::string title, int fontSize) :
    title_(std::move(title)),
    input_(enableTextInput({modalFrame().x + 40, modalFrame().y + 84, modalFrame().w - 80, fontSize}))
{
    auto accept = [this] { complete(input_.text); };
    onClick(accept);
    onBack(resultAction(std::nullopt));
    const auto footer = actionFooter(modalFrame());
    addChild<Button>("取消", footer.leading, 18)->onClick(backAction());
    auto* confirm = addChild<Button>("確認", footer.trailing, 18, true);
    confirm->onClick(accept);
    confirm->focus();
}

void InputBox::draw()
{
    auto& renderer = *UIRenderer::getInstance();
    const auto frame = modalFrame();
    renderer.fillColor(canvasScrim, 0, 0, -1, -1);
    modalShell(frame, title_);
    controlSurface({frame.x + 24, frame.y + 72, frame.w - 48, 56}, {.focused = true});

    const auto area = input_.area;
    const int fontSize = area.h;
    auto& font = *Font::getInstance();
    auto width = [&](const std::string& text) { return Font::getTextDrawSize(text) * fontSize / 2; };
    const int start = area.x - std::max(0, width(input_.text + input_.composition) + 4 - area.w);
    const int editX = start + width(input_.text);
    const int cursor = editX + width(input_.composition.substr(0, input_.cursor));
    const float bottom = float(area.y + fontSize - 1);
    const Color text{240, 230, 210, 255}, preedit{80, 190, 210, 255};
    renderer.pushClip(area);
    font.draw(input_.text, fontSize, start, area.y, text);
    if (!input_.composition.empty())
    {
        font.draw(input_.composition, fontSize, editX, area.y, preedit);
        renderer.drawLine(preedit, {float(editX), bottom}, {float(editX + width(input_.composition)), bottom});
        if (input_.selectionEnd > input_.cursor)
        {
            const int end = editX + width(input_.composition.substr(0, input_.selectionEnd));
            renderer.fillColor({80, 190, 210, 64}, cursor, area.y, end - cursor, fontSize);
        }
    }
    if (input_.active) renderer.drawLine(text, {float(cursor), float(area.y)}, {float(cursor), bottom});
    renderer.popClip();
}
