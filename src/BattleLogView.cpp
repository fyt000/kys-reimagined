#include "BattleLogView.h"
#include "ChessBattleTerms.h"
#include "BattleLogPresenter.h"
#include "ChessUiStyle.h"
#include "UIRenderer.h"
#include "UiFlow.h"
#include "UiGeometry.h"
#include "UiChoiceList.h"
#include "UiControls.h"
#include <cmath>
#include <format>

namespace
{
using namespace KysChess::ChessUiStyle;
constexpr UiRect frame{ 24, 24, 1232, 672 };
constexpr UiRect body{ 48, 132, 1184, 480 };
constexpr UiRect viewport{ body.x, body.y, body.w - 20, body.h - 20 };
constexpr int rowHeight = 28;
Color segmentColor(KysChess::Battle::BattleLogTextTone tone)
{
    using Tone = KysChess::Battle::BattleLogTextTone;
    switch (tone)
    {
    case Tone::AllyName:
    case Tone::HealValue:
    case Tone::Positive:
        return positive;
    case Tone::EnemyName:
    case Tone::Negative:
        return negative;
    case Tone::SkillName:
    case Tone::ResourceValue:
        return context;
    case Tone::DamageValue:
    case Tone::FormulaValue:
    case Tone::SystemAccent:
        return gold;
    case Tone::DurationValue:
    case Tone::ShieldValue:
        return { 190, 166, 255, 255 };
    case Tone::FrameValue:
        return muted;
    default:
        return ink;
    }
}
struct RoleFilter : UiRegion
{
    RoleFilter(UiRect area, std::string side, int& unit, const std::vector<BattleLogRoleFilterRow>& rows) :
        UiRegion(area), side(std::move(side)), unit(unit), rows(rows) {}

    std::string side;
    int& unit;
    const std::vector<BattleLogRoleFilterRow>& rows;

    void draw() override
    {
        auto area = bounds();
        auto state = interaction();
        controlSurface(area, state);
        controlLabel(UiGeometry::takeRight(area, 32), {}, Type::metadata, ink, Icon::Down, muted, 16);
        auto match = std::ranges::find(rows, unit, &BattleLogRoleFilterRow::id);
        controlLabel(area, side + "：" + (match == rows.end() ? "全部" : match->name), 18, controlText(state));
    }
};

// Snapshot the choices while the live battle keeps replacing its log.
struct RolePicker : UiScreen<int>
{
    explicit RolePicker(const RoleFilter& filter) : UiScreen(UiLayer::Overlay)
    {
        onBack(resultAction(filter.unit));
        addChild<UiCanvasRegion>()->onClick(backAction());
        choices = addChild<UiChoiceList>();
        options.emplace_back(-1, "全部" + filter.side);
        int selected{};
        for (const auto& row : filter.rows)
        {
            if (row.id == filter.unit) selected = int(options.size());
            options.emplace_back(row.id, row.name);
        }
        auto [x, y, w, h] = filter.bounds();
        int count = int(options.size());
        choices->layoutChoices({x, y + h + 4, w, std::min(8, count) * h}, count, h);
        choices->select(selected);
        choices->focus();
        choices->onClick([this] { complete(options[choices->selected()].first); });
    }

    void draw() override
    {
        const auto [x, y, w, h] = choices->viewport();
        popupSurface({x, y, w, h});
        choices->drawItems(choices->selected(), [&](int i, UiRect area, ControlState state) {
            controlButton(area, options[i].second, 18, state);
        });
    }

    UiChoiceList* choices{};
    std::vector<std::pair<int, std::string>> options;
};
}

BattleLogView::BattleLogView(BattleLogViewModel model, UiAction togglePause) : model_(std::move(model))
{
    body_ = addChild<UiScrollArea>(UiScrollArea::Keys::Pages);
    body_->setFollowLatest(model_.live);
    auto* actions = addChild<UiFocusGroup>();
    auto role = [&](int x, const char* side, int& unit, const auto& rows) {
        auto* filter = actions->addChild<RoleFilter>(UiRect{x, 80, 210, 40}, side, unit, rows);
        filter->onClick([this, filter](UiFlow ui) -> UiTask<> {
            RolePicker picker(*filter);
            filter->unit = co_await ui.run(picker);
            rebuildEntries();
        });
    };
    role(48, "我方", filter_.allyUnitId, model_.allies);
    role(266, "敵方", filter_.enemyUnitId, model_.enemies);

    using enum BattleLogEntryCategory;
    auto category = [&](BattleLogEntryCategory type, const char* label, int width = 74) {
        const int x = 488 + int(categories_.size()) * 80;
        auto* button = actions->addChild<Button>(label, UiRect{x, 80, width, 40}, 16);
        categories_.emplace_back(type, button);
        button->onClick([this, type] { filter_.category = type; rebuildEntries(); });
    };
    category(Any, "全部");
    category(Damage, "傷害");
    category(Heal, "治療");
    category(Status, "狀態");
    category(Cast, "施放");
    category(Lifecycle, "擊倒");
    category(BattleEnd, "結束", 88);
    reset_ = actions->addChild<Button>("重設", UiRect{1136, 80, 96, 40}, 16);
    reset_->onClick([this] { filter_ = {}; rebuildEntries(); });
    if (model_.live)
    {
        follow_ = actions->addChild<Button>("", UiRect{48, 632, 200, 44}, 18);
        follow_->onClick([this] { body_->setFollowLatest(!body_->followingLatest()); });
        pause_ = actions->addChild<Button>("", UiRect{264, 632, 200, 44}, 18);
        pause_->onClick(std::move(togglePause));
    }
    auto* close = actions->addChild<Button>(model_.live ? "關閉日誌" : "返回總覽", UiRect{1008, 632, 224, 44}, 18);
    close->focus();
    onBack(resultAction());
    close->onClick(backAction());
    rebuildEntries();
}

void BattleLogView::update(BattleLogViewModel model)
{
    std::optional<std::uint64_t> anchor;
    const auto offset = body_->offset();
    if (!body_->followingLatest() && !visible_.empty())
    {
        anchor = model_.entries[visible_[std::min(visible_.size() - 1, std::size_t(offset.y / rowHeight))]].sequence;
    }
    model_ = std::move(model);
    rebuildEntries();
    if (anchor)
    {
        auto row = std::ranges::find_if(visible_, [&](std::size_t index)
                                        {
                                            return model_.entries[index].sequence >= *anchor;
                                        });
        const float y = row == visible_.end() ? 0.0f : float(row - visible_.begin()) * rowHeight + std::fmod(offset.y, float(rowHeight));
        body_->scrollBy({0, y - body_->offset().y});
    }
}

void BattleLogView::rebuildEntries()
{
    visible_.clear();
    int width = viewport.w;
    for (std::size_t index = 0; index < model_.entries.size(); ++index)
    {
        const auto& entry = model_.entries[index];
        if (!battleLogEntryMatchesFilter(entry, filter_))
        {
            continue;
        }
        visible_.push_back(index);
        width = std::max(width, Font::getTextDrawSize(entry.plainText()) * 9 + 32);
    }
    body_->layout(viewport, { width, int(visible_.size()) * rowHeight + 16 });
    for (auto [type, button] : categories_) button->selected = filter_.category == type;
    reset_->setVisible(filter_.allyUnitId >= 0 || filter_.enemyUnitId >= 0 || filter_.category != BattleLogEntryCategory::Any);
    if (model_.live)
    {
        pause_->setEnabled(!model_.finished);
        pause_->text = model_.paused ? "繼續戰鬥" : "暫停戰鬥";
    }
}

void BattleLogView::draw()
{
    using namespace KysChess::ChessUiStyle;
    UIRenderer::getInstance()->fillColor(canvasScrim, 0, 0, -1, -1);
    panel(frame.x, frame.y, frame.w, frame.h);
    const std::string title = model_.title.empty() ? "本場戰鬥日誌" : model_.title;
    label(title, 24, 48, 38, gold, 600);
    const std::string summary = std::format("{} · {} · {} 筆", model_.resultText,
        KysChess::BattleTerms::formatBattleSeconds(model_.totalFrames), visible_.size());
    const int summaryWidth = Font::getTextDrawSize(summary) * 16 / 2;
    label(summary, 16, frame.x + frame.w - 24 - summaryWidth, 44, muted, summaryWidth + 8);
    if (model_.live)
    {
        follow_->selected = body_->followingLatest();
        follow_->text = follow_->selected ? "✓ 追蹤最新" : "追蹤最新";
    }
    panel(body.x, body.y, body.w, body.h, quietFill);
    if (model_.omittedEntries > 0)
        label(std::format("另有 {} 筆較早記錄未保留", model_.omittedEntries), 16, 488, 646, muted, 496);
    const auto clip = body_->clipContent();
    const auto offset = body_->offset();
    const int begin = std::max(0, int(offset.y) / rowHeight);
    const int end = std::min(int(visible_.size()), (int(offset.y) + viewport.h) / rowHeight + 1);
    for (int row = begin; row < end; ++row)
    {
        const auto& entry = model_.entries[visible_[row]];
        const int y = body.y + 8 + row * rowHeight - int(offset.y);
        int x = body.x + 12 - int(offset.x);
        for (const auto& segment : entry.segments)
        {
            Font::getInstance()->draw(segment.text, 18, x, y, segmentColor(segment.tone));
            x += Font::getTextDrawSize(segment.text) * 9;
        }
    }
    if (visible_.empty())
        label("當前篩選下沒有符合的記錄。", 18, body.x + 16, body.y + 16, muted, body.w - 32);
}
