#include "UISave.h"
#include "Button.h"
#include "ChessSaveFile.h"
#include "ChessTalent.h"
#include "ChessUiCommon.h"
#include "ExternalJsonFileTransfer.h"
#include "FileUtil.h"
#include "GameSave.h"
#include "Save.h"
#include "UiControls.h"
#include "UiFlow.h"
#include <format>

namespace
{
using namespace KysChess::ChessUiStyle;

struct Slot : UiRegion
{
    Slot(int number, int y) : UiRegion({176, y, 736, 60}), number(number),
        title(number == Save::AutoSlot ? "自動檔" : std::format("進度{:02}", number)) {}

    int number;
    std::string title, timestamp, status;
    Button* exportButton{};

    void refresh()
    {
        const auto file = Save::getInstance()->getFilename(number);
        timestamp = FileUtil::getFileTime(file);
        exportButton->setEnabled(!timestamp.empty());
        status = timestamp.empty() ? "空檔" : "已儲存";
        if (auto slot = KysChess::readChessSaveSlotFile(file))
            if (auto talent = KysChess::parseChessTalent(slot->checkpoint.replay.header.talent))
                status = std::format("{} · 第{}關", KysChess::chessTalentName(*talent), slot->checkpoint.state.fight + 1);
    }

    void draw() override
    {
        auto state = interaction();
        state.hovered |= state.focused;
        const auto frame = bounds();
        controlSurface(frame, state);
        label(title, 24, frame.x + 14, frame.y + 18, ink, 170);
        label(status, 20, frame.x + 194, frame.y + 20, timestamp.empty() ? muted : ink, 240);
        label(timestamp, 16, frame.x + 454, frame.y + 23, muted, 270);
    }

    UiTask<> exportJson(UiFlow ui)
    {
        std::string payload;
        if (!Save::getInstance()->exportSlotJson(number, payload))
        {
            co_await KysChess::showChessMessage(ui, title + " 目前沒有可匯出的 JSON 存檔。");
            co_return;
        }
        auto result = co_await ExternalJsonFileTransfer::exportJson(ui, title + " 匯出 JSON",
            std::format("kys-save-{}.json", number), payload);
        if (result.status == ExternalJsonTransferStatus::Error)
            co_await KysChess::showChessMessage(ui, title + " 匯出失敗。\n" + result.error);
    }

    UiTask<> importJson(UiFlow ui)
    {
        auto result = co_await ExternalJsonFileTransfer::importJson(ui, title + " 匯入 JSON");
        if (result.status == ExternalJsonTransferStatus::Cancelled) co_return;
        if (result.status == ExternalJsonTransferStatus::Error)
            co_await KysChess::showChessMessage(ui, title + " 匯入失敗。\n" + result.error);
        else if (!Save::getInstance()->importSlotJson(number, result.text))
            co_await KysChess::showChessMessage(ui, title + " 匯入失敗，請確認內容是完整存檔或離線對戰 JSON。");
        else refresh();
    }
};
}

UISave::UISave(Mode mode) : mode_(mode)
{
    setFocusNavigation(UiFocusDirection::Vertical);
    onBack(resultAction(false));
    const int last = mode == Mode::Load ? Save::AutoSlot : Save::AutoSlot - 1;
    for (int i = 1; i <= last; ++i)
    {
        const int y = 128 + (i - 1) * 64;
        auto* row = addChild<UiFocusGroup>(UiFocusDirection::Horizontal);
        auto* slot = row->addChild<Slot>(i, y);
        slot->onClick([this, i](UiFlow ui) -> UiTask<> {
            if (mode_ == Mode::Load)
            {
                if (co_await loadGame(ui, i)) complete(true);
            }
            else if (saveGame(ui, i)) complete(true);
            else co_await KysChess::showChessMessage(ui, "存檔寫入失敗！");
        });
        auto transfer = [&](const char* name, int x, auto action) {
            auto* button = row->addChild<Button>(name, UiRect{x, y + 10, 88, 40}, Type::metadata);
            button->action = true;
            button->onClick([slot, action](UiFlow ui) { return (slot->*action)(ui); });
            return button;
        };
        slot->exportButton = transfer("匯出", 920, &Slot::exportJson);
        transfer("匯入", 1016, &Slot::importJson);
        slot->refresh();
    }
    addChild<Button>("返回", UiRect{Engine::getInstance()->getUIWidth() - 152, 16, 120, 44}, 20, false, Icon::Left)
        ->onClick(backAction());
}

void UISave::draw()
{
    page(mode_ == Mode::Save ? "儲存進度" : "載入進度", "選擇存檔，或直接匯出／匯入 JSON", Type::pageTitle);
    panel(160, 96, 960, 496);
}
