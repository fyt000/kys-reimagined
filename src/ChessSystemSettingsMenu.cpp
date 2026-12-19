#include "ChessSystemSettingsMenu.h"
#include "SystemSettings.h"
#include "UiControls.h"
#include "UiGeometry.h"
#include "UIRenderer.h"

#include "BattleScenePauseControl.h"
#include "Button.h"
#include "ChessUiStyle.h"
#include "UiFlow.h"
#include <format>

namespace KysChess
{
namespace
{
using namespace ChessUiStyle;

constexpr UiRect panelFrame{ 260, 24, 760, 672 };
constexpr int rowX = panelFrame.x + 36;
constexpr int rowWidth = panelFrame.w - 72;
constexpr int rowHeight = 34;
constexpr int rowGap = 4;
constexpr int trackInset = 250;
constexpr int trackWidth = rowWidth - 340;
constexpr Color trackBackground{ 59, 54, 45, 230 };

constexpr int displayHeaderY = panelFrame.y + 62;
constexpr int displayRowsY = displayHeaderY + 24;
constexpr int audioHeaderY = displayRowsY + 6 * (rowHeight + rowGap) + 12;
constexpr int audioRowsY = audioHeaderY + 24;
constexpr int systemHeaderY = audioRowsY + 2 * (rowHeight + rowGap) + 12;
constexpr int systemRowsY = systemHeaderY + 24;

UiRect sectionRowFrame(int baseY, int index)
{
    return { rowX, baseY + index * (rowHeight + rowGap), rowWidth, rowHeight };
}

ActionFooter footer()
{
    return actionFooter({ rowX - 16, panelFrame.y, rowWidth + 32, panelFrame.h - 20 }, (rowWidth - 24) / 2, 40);
}

int textY(UiRect frame)
{
    return frame.y + (frame.h - Type::body) / 2;
}

void drawRow(const UiRegion& control, const std::string& title)
{
    const auto frame = control.bounds();
    auto state = control.interaction();
    state.quiet = true;
    if (state.hovered || state.focused) controlSurface(frame, state);
    Font::getInstance()->draw(title, Type::body, frame.x + 14, textY(frame), ink);
}

struct Toggle : UiRegion
{
    Toggle(UiRect row, const char* title, bool& value, SystemSettings::Preview& preview) :
        UiRegion(row), label(title), checked(value)
    {
        onClick([this, &preview] { checked = !checked; preview.apply(); });
    }

    void draw() override
    {
        drawRow(*this, label);
        const int x = bounds().x + bounds().w - 68, y = bounds().y + (bounds().h - 26) / 2;
        auto& renderer = *UIRenderer::getInstance();
        renderer.fillRoundedRect(checked ? actionHoverFill : trackBackground, x, y, 56, 26, 13);
        renderer.fillRoundedRect(checked ? gold : muted, x + (checked ? 32 : 3), y + 3, 20, 20, 10);
    }

    const char* label;
    bool& checked;
};

struct Volume : UiSlider
{
    Volume(UiRect row, const char* title, int& value, SystemSettings::Preview& preview) :
        UiSlider(row, trackInset, trackWidth, value, [&preview] { preview.apply(); }), label(title) {}

    void draw() override
    {
        drawRow(*this, label);
        const int x = bounds().x + trackInset, y = bounds().y + bounds().h / 2 - 4;
        const int fill = trackWidth * value() / 100;
        auto& renderer = *UIRenderer::getInstance();
        renderer.fillRoundedRect(trackBackground, x, y, trackWidth, 8, 4);
        renderer.fillRoundedRect(gold, x, y, fill, 8, 4);
        renderer.fillRoundedRect(ink, x + fill - 10, y - 6, 20, 20, 10);
        Font::getInstance()->draw(std::format("{}%", value()), Type::body, bounds().x + bounds().w - 64, textY(bounds()), muted);
    }

    const char* label;
};

struct Segments : UiChoice
{
    Segments(UiRect row, const char* title, std::vector<std::string> labels, int selected, std::function<void(int)> edit) :
        UiChoice(int(labels.size()), selected, std::move(edit)), label(title), options(std::move(labels))
    {
        setFrame(row);
        auto strip = UiGeometry::inset(row, 12, 3);
        for (int i = getChildCount() - 1; i >= 0; --i) option(i).setFrame(UiGeometry::takeRight(strip, 84, 6));
    }

    void draw() override
    {
        Font::getInstance()->draw(label, Type::body, bounds().x + 14, textY(bounds()), ink);
        for (int i = 0; i < getChildCount(); ++i)
        {
            auto state = option(i).interaction();
            state.selected = i == selected();
            controlButton(option(i).bounds(), options[i], Type::metadata, state);
        }
    }

    const char* label;
    std::vector<std::string> options;
};

struct SettingsMenu : UiScreen<bool>
{
    explicit SettingsMenu(SystemSettings::Preview& preview)
    {
        setFocusNavigation(UiFocusDirection::Vertical);
        auto& data = preview.data();
        auto toggle = [&](int i, const char* label, bool& value) {
            addChild<Toggle>(sectionRowFrame(displayRowsY, i), label, value, preview);
        };
        toggle(0, "手動鏡頭", data.manualCamera);
        toggle(1, "顯示戰鬥日誌", data.showBattleLog);
        toggle(2, "紙片3D戰場", data.paperBattleView);
        toggle(3, "戰場迷霧與光照", data.battleFogOfWar);
        toggle(4, "戰前點擊空白處繼續", data.preBattleTapAnywhere);
        addChild<Segments>(sectionRowFrame(displayRowsY, 5), "環形特效繪製方式", std::vector<std::string>{"預繪 2×", "跟隨場景", "螢幕原生"},
            int(data.ringRendering), [&](int i) { data.ringRendering = RingRendering(i); preview.apply(); });
        addChild<Volume>(sectionRowFrame(audioRowsY, 0), "音樂", data.musicVolume, preview);
        addChild<Volume>(sectionRowFrame(audioRowsY, 1), "音效", data.soundVolume, preview);

        std::vector<std::string> speeds;
        for (int speed : {2, 1, 0}) speeds.emplace_back(battleSpeedDisplayText(speed));
        addChild<Segments>(sectionRowFrame(systemRowsY, 0), "戰鬥速度", std::move(speeds), 2 - data.battleSpeed,
            [&](int i) { data.battleSpeed = 2 - i; preview.apply(); });
        addChild<Segments>(sectionRowFrame(systemRowsY, 1), "文字", std::vector<std::string>{"繁體", "簡體"},
            int(data.simplifiedChinese), [&](int i) { data.simplifiedChinese = i == 1; preview.apply(); });
        if (Engine::supportsDesktopFullscreen())
            addChild<Toggle>(sectionRowFrame(systemRowsY, 2), "無邊框全螢幕 (F10)", data.borderlessFullscreen, preview);

        for (bool done : {true, false})
        {
            const auto frame = done ? footer().trailing : footer().leading;
            addChild<Button>(done ? "完成" : "取消", frame, Type::sectionTitle, done)->onClick(resultAction(done));
        }
        onBack(resultAction(false));
    }

    void draw() override
    {
        auto& renderer = *UIRenderer::getInstance();
        renderer.fillColor(canvasScrim, 0, 0, -1, -1);
        modalShell(panelFrame, "系統設定");
        renderer.fillRoundedRect(line, rowX, footer().leading.y - 16, rowWidth, 1, 0);
        auto& font = *Font::getInstance();
        font.draw("戰場顯示", Type::metadata, rowX + 14, displayHeaderY, muted);
        font.draw("音訊", Type::metadata, rowX + 14, audioHeaderY, muted);
        font.draw("系統", Type::metadata, rowX + 14, systemHeaderY, muted);
    }
};
}

UiTask<> showChessSystemSettings(UiFlow ui)
{
    SystemSettings::Preview preview(*SystemSettings::getInstance());
    SettingsMenu menu(preview);
    if (co_await ui.run(menu)) preview.commit();
}
} // namespace KysChess
