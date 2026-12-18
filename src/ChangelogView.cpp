#include "ChangelogView.h"
#include "ChessUiStyle.h"
#include "UIRenderer.h"
#include "Button.h"
#include "UiGeometry.h"

namespace
{
using namespace KysChess::ChessUiStyle;

constexpr UiRect titleFrame{ 80, 32, 1120, 64 };
constexpr UiRect versionsPanel{ 80, 108, 248, 580 };
constexpr UiRect releasePanel{ 340, 108, 860, 580 };
constexpr UiRect versionsFrame{ 96, 160, 196, 504 };
constexpr UiRect bodyFrame{ 364, 208, 792, 456 };
constexpr UiRect backFrame{ 1016, 42, 160, 44 };
constexpr int versionRowHeight = 56;

}    //namespace

ChangelogView::ChangelogView(ChangelogData data) : data_(std::move(data))
{
    setFocusNavigation(UiFocusDirection::Horizontal);
    if (!data_.releases.empty())
    {
        versions_ = addChild<UiChoiceList>(UiScrollArea::Keys::Vertical);
        versions_->layoutChoices(versionsFrame, static_cast<int>(data_.releases.size()), versionRowHeight);
        body_ = addChild<UiScrollArea>(UiScrollArea::Keys::Vertical);
        versions_->focus();
    }
    onBack(resultAction());
    addChild<Button>("返回", backFrame, Type::body, false, Icon::Left)->onClick(backAction());
}

void ChangelogView::layout()
{
    if (!versions_ || displayedRelease_ == versions_->selected())
    {
        return;
    }

    displayedRelease_ = versions_->selected();
    rows_.clear();
    int y = 4;
    for (const auto& entry : data_.releases[displayedRelease_].lines)
    {
        const bool category = entry.kind == ChangelogLineKind::Category;
        const bool bullet = entry.kind == ChangelogLineKind::Bullet;
        const int x = category ? 0 : bullet ? 26 + std::min(entry.indent, 16) * 5 : 8;
        const int size = category ? Type::sectionTitle : Type::body;
        const int width = bodyFrame.w - x;
        const int textWidth = width - (category ? 32 : 10);
        auto lines = KysChess::wrapDisplayText(entry.text, textWidth * 2 / size, true,
            KysChess::DisplayTextWrapping::Prose);
        const int height = int(lines.size()) * (size + 6) + (category ? 12 : 0);
        if (category && !rows_.empty())
        {
            y += 10;
        }
        rows_.push_back({ entry.kind, std::move(lines), { x, y, width, height } });
        y += height + (category ? 10 : 4);
    }
    body_->layout(bodyFrame, { bodyFrame.w, y });
    body_->scrollBy({ 0, -body_->offset().y });
}

void ChangelogView::draw()
{
    popupSurface(titleFrame);
    label("更新日誌", Type::pageTitle, titleFrame.x + 24, titleFrame.y + 20, gold, 320);
    if (versions_)
    {
        drawVersions();
        drawRelease();
    }
    else
    {
        const UiRect emptyFrame{ titleFrame.x, releasePanel.y, titleFrame.w, releasePanel.h };
        popupSurface(emptyFrame);
        label(data_.error.empty() ? "目前沒有更新內容。" : data_.error,
            Type::body, emptyFrame.x + 24, emptyFrame.y + 24, muted, emptyFrame.w - 48);
    }
}

void ChangelogView::drawVersions()
{
    popupSurface(versionsPanel);
    label("版本", Type::metadata, versionsFrame.x + 8, versionsPanel.y + 18, muted, versionsFrame.w - 8);

    versions_->drawItems(displayedRelease_, [&](int index, UiRect area, ControlState state) {
        const auto& entry = data_.releases[index];
        const auto row = UiGeometry::inset(area, 2);
        controlSurface(row, state);
        const int titleY = row.y + (entry.date.empty() ? 17 : 7);
        label(entry.title, Type::body, row.x + 12, titleY, state.selected ? gold : ink, row.w - 24);
        if (!entry.date.empty())
        {
            label(entry.date, Type::metadata, row.x + 12, row.y + 28, muted, row.w - 24);
        }
    });
}

void ChangelogView::drawRelease()
{
    popupSurface(releasePanel);
    const auto& entry = data_.releases[displayedRelease_];
    label(entry.title, 30, bodyFrame.x + 8, releasePanel.y + (entry.date.empty() ? 31 : 20), gold, bodyFrame.w - 16);
    if (!entry.date.empty())
    {
        label(entry.date, Type::metadata, bodyFrame.x + 8, releasePanel.y + 55, muted, bodyFrame.w - 16);
    }

    auto* renderer = UIRenderer::getInstance();
    renderer->fillColor(line, bodyFrame.x, bodyFrame.y - 12, bodyFrame.w + 20, 1);
    if (body_->hasKeyboardFocus())
    {
        renderer->drawRoundedRect(focusLine, bodyFrame.x - 3, bodyFrame.y - 3,
            bodyFrame.w + 26, bodyFrame.h + 6, Spacing::controlCorner);
    }
    const auto clip = body_->clipContent();
    const int offset = static_cast<int>(body_->offset().y);
    for (const auto& row : rows_)
    {
        const int y = bodyFrame.y + row.frame.y - offset;
        if (y + row.frame.h <= bodyFrame.y)
        {
            continue;
        }
        if (y >= bodyFrame.y + bodyFrame.h)
        {
            break;
        }
        const int x = bodyFrame.x + row.frame.x;
        const bool category = row.kind == ChangelogLineKind::Category;
        if (category)
        {
            panel(x, y, row.frame.w, row.frame.h, activeFill);
            renderer->fillColor(gold, x + 6, y + 7, 2, row.frame.h - 14);
        }
        else if (row.kind == ChangelogLineKind::Bullet)
        {
            renderer->fillColor(row.frame.x > 26 ? muted : gold, x - 13, y + 8, 4, 4);
        }
        const int size = category ? Type::sectionTitle : Type::body;
        int textY = y + (category ? 6 : 0);
        for (const auto& text : row.lines)
        {
            Font::getInstance()->draw(text, size, x + (category ? 16 : 0), textY, category ? gold : ink);
            textY += size + 6;
        }
    }
}
