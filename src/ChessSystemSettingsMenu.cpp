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

constexpr int panelWidth = 1056;
constexpr int rowX = (1280 - panelWidth) / 2 + 32;
constexpr int rowWidth = panelWidth - 64;
constexpr int rowHeight = 40;
constexpr int rowStep = rowHeight + 4;
constexpr int columnGap = 32;
constexpr int trackInset = 172;
constexpr int trackWidth = rowWidth - trackInset - 92;
constexpr Color trackBackground{ 19, 16, 12, 158 };

UiRect sectionRowFrame(int baseY, int index)
{
    return { rowX, baseY + index * rowStep, rowWidth, rowHeight };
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
    Font::getInstance()->draw(title, Type::body, frame.x + 14, textY(frame), state.disabled ? muted : ink);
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

struct Slider : UiSlider
{
    Slider(UiRect row, const char* title, int& value, std::function<void()> changed = [] {}) :
        UiSlider(row, trackInset, trackWidth, value, std::move(changed)), label(title) {}

    void draw() override
    {
        drawRow(*this, label);
        const int x = bounds().x + trackInset, y = bounds().y + bounds().h / 2 - 4;
        const int fill = trackWidth * value() / 100;
        auto& renderer = *UIRenderer::getInstance();
        renderer.fillRoundedRect(trackBackground, x, y, trackWidth, 8, 4);
        renderer.fillRoundedRect(enabled() ? gold : disabledFill, x, y, fill, 8, 4);
        renderer.fillRoundedRect(enabled() ? ink : muted, x + fill - 10, y - 6, 20, 20, 10);
        const auto text = enabled() ? std::format("{}%", value()) : "—";
        Font::getInstance()->draw(text, Type::body, bounds().x + bounds().w - 64, textY(bounds()), muted);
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
    const int gridRows;
    const UiRect panelFrame{rowX - 32, 24 + (4 - gridRows) * rowStep / 2, panelWidth, 672 - (4 - gridRows) * rowStep};
    const int headerY = panelFrame.y + 66;
    const int gridY = headerY + 24;
    const int appearanceY = gridY + gridRows * rowStep + 28;
    const int audioHeaderY = appearanceY + 3 * rowStep + 24;
    const int audioRowsY = audioHeaderY + 24;

    UiRect columnRow(int column, int row) const
    {
        return UiGeometry::gridCell(sectionRowFrame(gridY, row), column, 2, 1, {columnGap, 0});
    }

    UiRect appearanceRow(int column) const
    {
        return UiGeometry::gridCell(sectionRowFrame(appearanceY, 0), column, 2, 1, {columnGap, 0});
    }

    ActionFooter footer() const
    {
        return actionFooter({ rowX - 16, panelFrame.y, rowWidth + 32, panelFrame.h - 12 }, (rowWidth - columnGap) / 2, 44);
    }

    SettingsMenu(SystemSettings::Preview& preview, SettingsMode mode) :
        gridRows(mode == SettingsMode::Chess ? 4 : 2)
    {
        setFocusNavigation(UiFocusDirection::Spatial);
        auto& data = preview.data();
        const bool chess = mode == SettingsMode::Chess;
        if (chess)
        {
            addChild<Toggle>(columnRow(0, 0), "手動鏡頭", data.manualCamera, preview);
            addChild<Toggle>(columnRow(0, 1), "顯示戰鬥日誌", data.showBattleLog, preview);
            addChild<Toggle>(columnRow(0, 2), "紙片3D戰場", data.paperBattleView, preview);
        }
        addChild<Toggle>(columnRow(0, chess ? 3 : 0), "戰場迷霧與光照", data.battleFogOfWar, preview);
        if (!chess)
            addChild<Toggle>(columnRow(0, 1), "畫面震動", data.swarmScreenShake, preview);
        if (chess)
        {
            std::vector<std::string> speeds;
            for (int speed : {2, 1, 0}) speeds.emplace_back(battleSpeedDisplayText(speed));
            addChild<Segments>(columnRow(1, 0), "戰鬥速度", std::move(speeds), 2 - data.battleSpeed,
                [&](int i) { data.battleSpeed = 2 - i; preview.apply(); });
        }
        addChild<Segments>(columnRow(1, chess ? 1 : 0), "文字", std::vector<std::string>{"繁體", "簡體"},
            int(data.simplifiedChinese), [&](int i) { data.simplifiedChinese = i == 1; preview.apply(); });
        if (chess)
            addChild<Toggle>(columnRow(1, 2), "戰前點擊空白處繼續", data.preBattleTapAnywhere, preview);
        if (Engine::supportsDesktopFullscreen())
            addChild<Toggle>(columnRow(1, chess ? 3 : 1), "無邊框全螢幕 (F10)", data.borderlessFullscreen, preview);

        addChild<Segments>(appearanceRow(0), "面板背景", std::vector<std::string>{"原版", "毛玻璃"},
            int(data.acrylicPanels), [this, &data](int i) {
                data.acrylicPanels = i == 1;
                enableAcrylicControls(data.acrylicPanels);
            });
        auto strip = UiGeometry::inset(appearanceRow(1), 12, 3);
        reset = addChild<Button>("重設模糊與透明度", UiGeometry::takeRight(strip, 174), Type::metadata, false, Icon::Refresh);
        reset->onClick([&data] {
            const SystemSettingsData defaults;
            data.panelBlur = defaults.panelBlur;
            data.panelTransparency = defaults.panelTransparency;
        });
        blur = addChild<Slider>(sectionRowFrame(appearanceY, 1), "模糊程度", data.panelBlur);
        transparency = addChild<Slider>(sectionRowFrame(appearanceY, 2), "透明度", data.panelTransparency);
        enableAcrylicControls(data.acrylicPanels);

        auto applyVolume = [&preview] { preview.apply(); };
        addChild<Slider>(sectionRowFrame(audioRowsY, 0), "音樂", data.musicVolume, applyVolume);
        addChild<Slider>(sectionRowFrame(audioRowsY, 1), "音效", data.soundVolume, applyVolume);

        for (bool done : {true, false})
        {
            const auto frame = done ? footer().trailing : footer().leading;
            addChild<Button>(done ? "完成" : "取消", frame, Type::sectionTitle, done)->onClick(resultAction(done));
        }
        onBack(resultAction(false));
    }

    void enableAcrylicControls(bool enabled)
    {
        reset->setEnabled(enabled);
        blur->setEnabled(enabled);
        transparency->setEnabled(enabled);
    }

    bool onNavigate(UiNavigation nav) override
    {
        if (!nav.dy()) return false;
        // Full-width rows are directly above or below either column.
        const auto origin = focusedChild() == reset ? appearanceRow(1) : focusedChild()->bounds();
        focusChild(spatialUiFocus(focusedIndex(), getChildCount(), nav, [&](int i) {
            auto frame = getChild(i)->bounds();
            if (getChild(i) == reset) frame = appearanceRow(1);
            if (frame.w == rowWidth || (frame.y == appearanceY && !reset->enabled()))
                frame = {origin.x, frame.y, origin.w, frame.h};
            return frame;
        }, [&](int i) { return getChild(i)->available(); }));
        return true;
    }

    void draw() override
    {
        auto& renderer = *UIRenderer::getInstance();
        renderer.fillColor(canvasScrim, 0, 0, -1, -1);
        panel(panelFrame);
        label("系統設定", Type::pageTitle, rowX + 14, panelFrame.y + 22, gold);
        renderer.fillColor(line, panelFrame.x + panelFrame.w / 2, headerY, 1, gridRows * rowStep + 20);
        for (int y : {appearanceY - 16, audioHeaderY - 14, footer().leading.y - 16})
            renderer.fillColor(line, rowX, y, rowWidth, 1);
        auto& font = *Font::getInstance();
        font.draw("戰場顯示", Type::metadata, columnRow(0, 0).x + 14, headerY, muted);
        font.draw("系統", Type::metadata, columnRow(1, 0).x + 14, headerY, muted);
        font.draw("彈窗與提示固定使用深度模糊", Type::metadata, appearanceRow(1).x + 14,
            appearanceY + (rowHeight - Type::metadata) / 2, muted);
        font.draw("音訊", Type::metadata, rowX + 14, audioHeaderY, muted);
    }

    Button* reset{};
    Slider* blur{};
    Slider* transparency{};
};
}

UiTask<> showSystemSettings(UiFlow ui, SettingsMode mode)
{
    SystemSettings::Preview preview(*SystemSettings::getInstance());
    SettingsMenu menu(preview, mode);
    if (co_await ui.run(menu)) preview.commit();
}
} // namespace KysChess
