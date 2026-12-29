#include "ChessPreparationScreen.h"
#include "Button.h"
#include "ChessEquipment.h"
#include "ChessItemDefinition.h"
#include "ChessRoleDefinition.h"
#include "ChessNeigong.h"
#include "ChessManagementRules.h"
#include "ChessGuiBattleFlow.h"
#include "ChessGuiSessionAdapter.h"
#include "UIRenderer.h"
#include "UiFlow.h"

#include "ChessCharacterUi.h"
#include "ChessGameQueries.h"
#include "ChessMenuFormatting.h"
#include "ChessPresentationHelpers.h"
#include "ChessProgressionPlan.h"
#include "ChessProgressionScreen.h"
#include "ChessProtagonist.h"
#include "ChessTalentUi.h"
#include "ChessTips.h"
#include "ChessUiStyle.h"
#include "GameUtil.h"
#include "Save.h"
#include "TextureManager.h"
#include "UiGeometry.h"
#include "UiChoiceList.h"

#include <cmath>
#include <array>
#include <format>
#include <limits>
#include <ranges>
#include <utility>

namespace KysChess
{
namespace
{
using namespace ChessUiStyle;

constexpr int luckFeedbackDurationMs = 1440;

bool browsesBench(std::string_view key)
{
    return key == "bench-names" || key == "bench-prev" || key == "bench-next";
}

std::string movementWarning(ChessRuleErrorCode error)
{
    if (error == ChessRuleErrorCode::BenchFull) return "候補已滿 · 拖到候補棋子上可交換";
    if (error == ChessRuleErrorCode::DeploymentLimitExceeded) return "出戰已滿 · 拖到出戰棋子上可交換";
    if (error == ChessRuleErrorCode::ProtagonistRequired) return "小蝦米必須出戰，不可下陣";
    return {};
}

// Engine UI is fixed at 1280x720; the shared presentation layer scales canvas and touch coordinates.
void fill(UiRect frame, Color color, int radius = 0)
{
    UIRenderer::getInstance()->fillRoundedRect(color, frame.x, frame.y, frame.w, frame.h, radius);
}

std::string experiencePrice(const BalanceConfig& cfg)
{
    return std::format("花 {} 金購買 {} 點經驗", cfg.buyExpCost, cfg.buyExpAmount);
}

void experienceBar(UiRect frame, const ChessGameplayObservation& current, bool maxLevel)
{
    fill(frame, {12, 11, 10, 160}, 2);
    if (maxLevel) fill(frame, positive, 2);
    else if (current.experienceForNextLevel > 0 && current.experience > 0)
    {
        const int required = current.experienceForNextLevel;
        frame.w = std::max(4, frame.w * std::min(current.experience, required) / required);
        fill(frame, context, 2);
    }
}

}

struct ChessPreparationScreen::LevelCard final : UiFocusGroup
{
    explicit LevelCard(ChessPreparationScreen& host) : screen(host)
    {
        setVisible(false);
        onHover([] {});
    }

    void hide()
    {
        setVisible(false);
        if (screen.focusedChild() == this) screen.controls_->focus();
    }

    void show(UiRect anchor, ChessPreviewOverlay* overlay = nullptr)
    {
        clearChildren();
        drawing_ = {};
        const auto& current = screen.observation_;
        const auto& content = screen.session_.content();
        const auto& cfg = content.balance();
        const bool maxLevel = current.level >= cfg.maxLevel;
        const int bonusHeight = current.deploymentBonus > 0 ? 28 : 0;
        const auto frame = UiGeometry::placeNear(anchor, {384, (maxLevel ? 128 : 252) + bonusHeight}, {16, 16, 1248, 688},
            UiGeometry::Side::Below, UiGeometry::Alignment::Center);
        setFrame(frame).setVisible(true);
        // Keep the hover target continuous across the small gap below the source.
        if (!overlay) addChild<Widget>()->setFrame({anchor.x, anchor.y + anchor.h, anchor.w, frame.y - anchor.y - anchor.h});
        const auto [x, y, w, h] = UiGeometry::inset(frame, 16);
        auto recording = UIRenderer::getInstance()->record(drawing_);
        popupSurface(frame);
        label(std::format("等級 {}", current.level + 1), Type::sectionTitle, x, y, gold);
        const auto progress = maxLevel ? std::string("已達最高等級")
            : std::format("經驗 {} / {}", current.experience, current.experienceForNextLevel);
        label(progress, Type::body, x + w - displayTextAdvance(progress, Type::body), y + 2, context);
        if (bonusHeight)
            label(std::format("等級名額 {} · {} +{}", current.baseDeployment, current.deploymentBonusSources.front(),
                current.deploymentBonus), 16, x, y + (maxLevel ? 38 : 112), context, w);
        if (!maxLevel)
        {
            auto projected = screen.session_.state();
            const bool levelUp = ChessManagementRules::gainExperience(projected, content, cfg.buyExpAmount);
            const int required = current.experienceForNextLevel;
            experienceBar({x, y + 34, w, 5}, current, maxLevel);
            label(levelUp ? std::format("購買後升至 {} 級", projected.level + 1)
                          : std::format("購買後經驗 {} / {}", projected.experience, required),
                Type::body, x, y + 54, positive);
            const auto capacity = ChessManagementRules::maximumDeployment(projected, content);
            const auto bans = ChessManagementRules::maximumBanCount(projected, content);
            const auto change = [](int from, int to) {
                return from == to ? std::to_string(from) : std::format("{} → {}", from, to);
            };
            label(std::format("出戰上限 {}    封禁名額 {}", change(current.maximumDeployment, capacity),
                change(current.maximumBanCount, bans)), Type::body, x, y + 84, ink);

            const auto shortfall = chessGoldShortfall(cfg.buyExpCost, current.money);
            auto* buy = addChild<Button>(shortfall.empty() ? experiencePrice(cfg)
                : std::format("購買經驗 · {}", shortfall), UiRect{x, y + 120 + bonusHeight, w, 48}, Type::body,
                shortfall.empty(), Icon::Cultivation);
            buy->setEnabled(shortfall.empty());
            buy->onClick([this, anchor, overlay](UiFlow ui) {
                screen.confirmation_.reset();
                screen.requestAction(ui, {.type = ChessActionType::BuyExp}, {});
                show(anchor, overlay);
            });
        }
        auto* details = addChild<Button>("查看等級與商店機率", UiRect{x, y + h - 44, w, 44},
            Type::body, false, Icon::Right);
        details->onClick(overlay ? overlay->resultAction(true) : screen.levelAction(anchor));
        if (overlay) details->focus();
    }

    void draw() override { UIRenderer::getInstance()->draw(drawing_); }

    ChessPreparationScreen& screen;
    UIRenderer::Drawing drawing_;
};

namespace
{
std::string purchaseWarning(ChessRuleErrorCode error, int price, int money)
{
    if (error == ChessRuleErrorCode::InsufficientGold) return chessGoldShortfall(price, money);
    if (error == ChessRuleErrorCode::BenchFull) return "候補已滿";
    if (error == ChessRuleErrorCode::DeploymentLimitExceeded) return "出戰已滿";
    return {};
}

void outline(UiRect frame, Color color, int radius)
{
    UIRenderer::getInstance()->drawRoundedRect(color, frame.x, frame.y, frame.w, frame.h, radius);
}

void icon(Icon symbol, UiRect frame, Color color = gold)
{
    asset("chess-preparation", iconId(symbol), frame, false, color);
}

std::vector<PanelTextSourceRow> paragraph(const std::string& value)
{
    std::vector<PanelTextSourceRow> rows;
    for (const auto& part : wrapLines(value, 200))
        if (!part.empty()) rows.push_back({.text = part, .spacingAfter = 4});
    return rows;
}

}

ChessInfoCardContent ChessPreparationScreen::equipmentInfo(int id) const
{
    const auto& state = session_.state();
    const auto& content = session_.content();
    const auto& equipment = state.equipmentInventory.at(id);
    const auto metadata = chessEquipmentMetadata(content, equipment.itemId);
    const auto* wearer = rosterPiece(state, equipment.assignedChessInstanceId);
    const auto* recipient = page_.view == View::Equipment ? rosterPiece(state, page_.selection.instanceId) : wearer;
    const bool disguised = recipient && recipient->deployed && std::ranges::any_of(chessPreparationCombos(state, content),
        [&](const auto& row)
        {
            return row.progress.active && comboHasContributor(row.progress, recipient->instanceId)
                && synergyTier(row.definition->thresholds[row.progress.activeThresholdIndex].rules, SynergyMechanic::Disguise);
        });
    const std::string owner = wearer ? content.role(wearer->roleId)->Name : "行囊";
    const auto description = recipient && recipient != wearer ? owner + " → " + content.role(recipient->roleId)->Name
        : wearer ? owner + " · 已裝備" : "未裝備";
    return {metadata.name, description, chessRewardTierColor(metadata.tier), panelTextRowsForEquipment(content, metadata,
        recipient ? std::optional{recipient->roleId} : std::nullopt, state.backboneConvertedRoleId, disguised)};
}

struct ChessPreparationScreen::EquipmentPopover : UiFocusGroup
{
    enum Mode { Hover, Detailed, Touch };

    explicit EquipmentPopover(ChessPreparationScreen& screen)
        : screen(screen), body(addChild<ChessInspectorBody>())
    {
        close = addChild<UiRegion>();
        setVisible(false);
    }

    bool touchDetails() const { return getVisible() && mode == Touch; }

    void show(int id, UiRect anchor, Mode display = Hover)
    {
        mode = display;
        if (!getVisible() || equipmentId != id)
        {
            body->scrollBy({ -body->offset().x, -body->offset().y });
        }
        equipmentId = id;
        auto info = screen.equipmentInfo(id);
        title = std::move(info.title);
        tier = info.titleColor;
        context = std::move(info.description);
        // On touch, leave both the lineup and bench available for picking recipients.
        const bool touch = mode == Touch;
        close->setVisible(!touch);
        const int width = touch ? screen.shop_.w : 500;
        const int bodyWidth = width - 40;
        const int bodyTop = touch ? 56 : 84;
        const int fixedHeight = bodyTop + (touch ? 16 : 70);
        const int maxHeight = touch ? screen.bounds().h - screen.shop_.y - 12 : screen.bounds().h - 152;
        auto text = ChessInspectorBody::measureText({bodyWidth, maxHeight - fixedHeight}, info.rows, 17, mode != Hover);
        const int height = std::clamp(text.scrollHeight() + fixedHeight, touch ? screen.shop_.h : 200, maxHeight);
        const auto frame = touch ? UiRect{screen.shop_.x, screen.shop_.y, width, height}
            : UiGeometry::placeNear(anchor, { width, height },
                { 16, 80, screen.bounds().w - 32, screen.bounds().h - 152 },
                UiGeometry::Side::Left, UiGeometry::Alignment::Center);
        const int x = frame.x, y = frame.y;
        setFrame(frame);
        body->setText({ x + 20, y + bodyTop, bodyWidth, height - fixedHeight }, std::move(text));
        close->setFrame({ x + width - 52, y + 8, 44, 44 });
        setVisible(true);
    }

    void hide()
    {
        setVisible(false);
        if (screen.focusedChild() == this)
        {
            screen.controls_->focus();
        }
    }

    void draw() override
    {
        const auto frame = bounds();
        popupSurface(frame);
        fill({ frame.x + 20, frame.y + 20, 3, 28 }, tier);
        Font::getInstance()->draw(title, 22, frame.x + 36, frame.y + 24, tier);
        if (mode == Touch)
        {
            label(context, 17, frame.x + frame.w - 20 - displayTextAdvance(context, 17), frame.y + 26, muted);
            return;
        }
        Font::getInstance()->draw(context, 15, frame.x + 36, frame.y + 54, muted);
        controlSurface(close->bounds(), close->interaction());
        const auto button = close->bounds();
        icon(Icon::Close, { button.x + 12, button.y + 12, 20, 20 }, muted);
        const bool scrolls = body->maximum().y > 0;
        const auto hint = screen.touchInput_ ? (scrolls ? "拖曳捲動" : "點外側關閉")
            : scrolls ? "滾輪／拖曳／Page Up、Down 捲動" : screen.popoverShield_->getVisible() ? "已固定 · 點外側或按 Esc 關閉"
            : "點選裝備查看詳情";
        label(hint, 14, frame.x + 20, frame.y + frame.h - 40, muted);
    }

    PointerResult onPointerEvent(const PointerEvent& event) override
    {
        // The body gets first use of the wheel. Never page the shop behind it.
        return mode == Touch && event.phase == PointerPhase::Wheel ? PointerResult::Handled : PointerResult::Ignored;
    }

    bool onNavigate(UiNavigation navigation) override
    {
        return navigation.isScrollKey() && body->routeScrollKey(navigation);
    }

    ChessPreparationScreen& screen;
    ChessInspectorBody* body;
    Mode mode{};
    UiRegion* close{ };
    int equipmentId{ };
    std::string title;
    std::string context;
    Color tier{ };
};

struct ChessPreparationScreen::Cards : Widget
{
    explicit Cards(ChessPreparationScreen& screen) : screen(screen) { setEnabled(false); }

    ChessPreparationScreen& screen;

    void draw() override
    {
        const auto now = Engine::getTicks();
        // Draw stationary cards first and moving cards on top; tutorial overlays are still drawn by later children.
        for (const bool moving : { false, true })
        {
            for (const auto& card : screen.pieceCards_)
            {
                const auto motion = screen.cardMotions_.find(card.piece.instanceId);
                const bool active = motion != screen.cardMotions_.end() && motion->second.active(now);
                if (active == moving)
                {
                    screen.drawPieceCard(card, active ? motion->second.frame(now) : card.frame);
                }
            }
        }
        // Shop highlight encloses the full recruit card including the separate price button below it.
        for (const auto& card : screen.shopCards_)
        {
            if (card.emphasis.animated)
            {
                attentionOutline(card.frame, card.emphasis.color, card.emphasis.thickness);
            }
            fill({ card.frame.x + 1, card.frame.y + 3, 3, card.frame.h - 6 }, card.tier);
            if (card.banned)
            {
                bannedOutline(card.frame);
            }
        }
    }
};

struct ChessPreparationScreen::Guide : UiFocusGroup
{
    UIRenderer::Drawing content;

    void draw() override { UIRenderer::getInstance()->draw(content); }
};

ChessPreparationScreen::ChessPreparationScreen(const ChessGameSession& session, ChessGuiSessionAdapter& controller,
    const SystemSettingsData& preferences)
    : session_(session), controller_(controller), singleClickMovement_(preferences.preparationSingleClick),
      guideStep_(preferences.preparationGuideSeen ? -1 : 0)
{
    controls_ = addChild<UiFocusGroup>();
    addChild<Cards>(*this);
    guide_ = addChild<Guide>();
    levelCard_ = addChild<LevelCard>(*this);
    popoverShield_ = addChild<UiRegion>(UiRect{ 0, 0, 1280, 720 });
    popoverShield_->setVisible(false);
    equipmentPopover_ = addChild<EquipmentPopover>(*this);
    auto closePopover = [this]
    {
        dismissEquipmentPopover();
    };
    popoverShield_->onClick(closePopover);
    equipmentPopover_->close->onClick(std::move(closePopover));
    equipmentPopover_->onHover([] {});
    onHover([this] {
        if (!equipmentPopover_->touchDetails()) clearPreview();
    }, std::chrono::milliseconds(192));
    onBack([this] { dismiss(); });
    onOpen([this]
        {
            clearPointerInteraction();
            refreshRoster();
            touchInput_ = GameUtil::isMobileDevice();
            tipOffset_ = 0;
            rebuild();
        });
    onShortcut(SDLK_Q, [this] {
        if (replacementIncomingId_ >= 0) back();
        else if (guideStep_ >= 0) finishGuide();
        else complete(0);
    });
}

ChessPreparationScreen::Control& ChessPreparationScreen::button(std::string key, UiRect frame,
    std::optional<std::string> label, UiAction action, ChessPreparationButtonOptions options, UiFocusGroup* parent)
{
    if (replacementIncomingId_ >= 0 && label && key != "replace-cancel") options.enabled = false;
    if (guideStep_ >= 0 && !guideAllows(key)) options.enabled = false;
    if (!options.blockedReason.empty())
    {
        if (options.treatment == Treatment::Action) options.treatment = Treatment::Warning;
        options.touchConfirmation = false;
        options.confirmationLabel.clear();
        options.tooltip += " · " + options.blockedReason;
        action = [this, frame, reason = options.blockedReason] { showNotice(frame, reason, Notice::Warning); };
    }
    auto& control = *(parent ? parent : controls_)->addChild<Control>(*this, std::move(key));
    control.tooltip = std::move(options.tooltip);
    control.label = std::move(label);
    control.options = std::move(options);
    control.setFrame(frame).setEnabled(control.options.enabled);
    const bool inserted = controlsByKey_.emplace(control.key, &control).second;
    assert(inserted);
    if (action)
        control.onClick([this, &control, action = std::move(action)](UiFlow ui) {
            const bool recipient = control.avatarSource && control.avatarSource->kind != AvatarSource::Kind::Shop;
            if (!equipmentPopover_->touchDetails() || (!recipient && !browsesBench(control.key))) clearPreview();
            if (control.previewsLevel || !control.touchOpenLabel.empty()) openedFrom_ = control.bounds();
            const auto& options = control.options;
            const bool confirm = !options.confirmationLabel.empty() || (options.touchConfirmation && touchInput_ && !hasKeyboardFocus());
            if (confirmation_.confirm(control.key, confirm)) return action(ui);
            rebuild();
            return UiTask<>(boost::cobalt::noop{});
        });
    return control;
}

void ChessPreparationScreen::Control::draw()
{
    if (label)
    {
        auto state = interaction();
        const bool armed = screen.confirmation_.armedKey == key;
        state.hovered |= armed && enabled();
        state.focused |= armed && enabled();
        state.selected = options.selected;
        state.primary = options.treatment == Treatment::Primary;
        state.action = options.treatment == Treatment::Action;
        state.warning = options.treatment == Treatment::Warning;
        state.quiet = options.treatment == Treatment::Quiet;
        state.destructive = armed && !options.confirmationLabel.empty();
        const auto& caption = state.destructive ? options.confirmationLabel : *label;
        const auto frame = bounds();
        const int size = std::min(options.iconSize,
            caption.empty() ? frame.w : std::max(24, frame.w - 24 - Font::getTextDrawSize(caption) * 8));
        controlButton(frame, caption, 20, state, options.icon, options.color, size, options.color);
    }
    ChessPanelControl::draw();
    if (attention) attentionOutline(bounds(), *attention);
}

void ChessPreparationScreen::refreshRoster(const ChessAction* accepted)
{
    if (accepted) rosterOrder_.applyFormationOrder(*accepted);
    rosterOrder_.reconcile(session_.state());
    benchPages_.layout(int(rosterOrder_.bench.size()), benchColumns);
}

void ChessPreparationScreen::rebuild(std::string focus)
{
    if (focus.empty()) focus = focusKey();
    controlsByKey_.clear();
    controls_->clearChildren();
    inspectorScroll_ = nullptr;
    guide_->clearChildren();
    guide_->setVisible(guideStep_ >= 0);
    content_ = { };
    guide_->content = { };
    controls_->focus();
    tooltip_.reset();
    levelCard_->hide();
    // Bench navigation leaves the selected item, its effects and the reading position unchanged.
    if (!equipmentPopover_->touchDetails() || !browsesBench(focus)) equipmentPopover_->hide();
    popoverShield_->setVisible(false);
    previewPress_.reset();
    avatarDrag_.reset();
    page_.selection.reconcile(session_.state());
    observation_ = session_.observe();
    auto* engine = Engine::getInstance();
    setFrame({0, 0, engine->getUIWidth(), engine->getUIHeight()});
    pieceCards_.clear();
    shopCards_.clear();
    constexpr int gutter = 8;
    UiRect main{ 16, 70, bounds().w - 32, bounds().h - 70 - 12 };
    footer_ = UiGeometry::takeBottom(main, 52, gutter);
    inspector_ = UiGeometry::takeRight(main, std::max(300, bounds().w * 28 / 100), gutter);
    shop_ = UiGeometry::takeBottom(main, 172, gutter);
    bench_ = UiGeometry::takeBottom(main, 112, gutter);
    team_ = main;
    {
        auto recording = UIRenderer::getInstance()->record(content_);
        header();
        auto deploymentHelp = roster();
        shop();
        inspector();
        footer(deploymentHelp);
    }
    if (inspectorScroll_)
    {
        inspectorScroll_->setEnabled(guideStep_ < 0 && replacementIncomingId_ < 0);
        if (page_.scrollY) inspectorScroll_->scrollBy({0, *page_.scrollY - inspectorScroll_->offset().y});
    }
    for (auto& [key, control] : controlsByKey_) control->bindPreview();
    if (guideStep_ >= 0) guide();
    layout();
    if (guideStep_ >= 0 && !guideAllows(focus)) focus = "guide-next";
    if (focus == "inspector-scroll" && inspectorScroll_ && inspectorScroll_->available()) inspectorScroll_->focus();
    else if (auto* focused = findControl(focus); focused && focused->available()) focused->focus();
    else controls_->navigateFocus({UiNavigation::Next});
}

void ChessPreparationScreen::stageSummary(UiRect frame)
{
    auto& stage = button("difficulty", frame, "", [this](UiFlow ui) -> UiTask<void>
        {
            co_await showChessProgressionScreen(ui, session_);
        });
    stage.tooltipBelow = true;
    stage.tooltip = "點擊開啟完整賽程圖";
    stage.touchOpenLabel = "查看賽程圖";
    auto& rows = stage.tooltipRows;
    const auto roadmap = buildChessProgressionRoadmap(session_.state(), session_.content());
    const auto& node = *roadmap.currentNode();
    const auto& act = *roadmap.currentAct();
    const auto difficulty = chessDifficultyDisplayName(observation_.difficulty);
    const Color difficultyColor = observation_.difficulty == Difficulty::Hard ? negative
        : observation_.difficulty == Difficulty::Easy ? positive : gold;

    if (roadmap.campaignComplete)
    {
        rows.push_back({ .text = "本局已通關 · 遠征模式開放", .spacingAfter = 4, .tone = PanelTextTone::Heading });
    }
    else
    {
        rows.push_back({
            .text = std::format("第{}卷 · {} · 第 {} 關{}", act.actIndex + 1, act.venueName, node.fightNumber,
                node.isFinal ? " · 終局決戰" : node.isMilestone ? " · 關隘試煉" : ""),
            .spacingAfter = 4, .tone = PanelTextTone::Heading,
        });
        rows.push_back({
            .text = std::format("敵方 {} 名（{}–{}★） · 基礎賞金 +{} 金 · +{} 經驗",
                node.enemyCount, node.enemyMinStar, node.enemyMaxStar, node.baseGold, node.experience),
        });
        if (node.enemyEquipmentCount > 0)
        {
            rows.push_back({ .text = progressionEnemyArmedDetail(node) });
        }
        for (const auto& reward : node.rewards)
        {
            rows.push_back({ .text = reward.detail, .tone = PanelTextTone::Effect });
        }
    }

    const Color stageAccent = node.isFinal ? negative : node.isMilestone ? gold : ink;
    const Color accent = roadmap.campaignComplete ? positive
        : (node.isFinal || node.isMilestone) ? stageAccent
        : progressionThemeAccent(act.theme);

    // Draw the painted backdrop directly onto the header layer so button hover tint and focus outlines render above it.
    drawProgressionStageStrip(act.theme, frame);
    fill(frame, { 18, 16, 14, 108 }, Spacing::controlCorner);
    outline(frame, { accent.r, accent.g, accent.b, 115 }, Spacing::controlCorner);
    fill({ frame.x + 1, frame.y + 4, 3, frame.h - 8 }, accent, 1);

    auto recording = stage.record();
    int x = frame.x + 12;
    if (roadmap.campaignComplete)
    {
        label("已通關", Type::body, x, frame.y + (frame.h - Type::body) / 2 - 1, positive);
        x += displayTextAdvance("已通關", Type::body) + 10;
    }
    else
    {
        const auto number = std::to_string(node.fightNumber);
        const auto total = std::format("/{}", roadmap.nodes.size());
        label(number, 22, x, frame.y + (frame.h - 22) / 2, stageAccent);
        x += displayTextAdvance(number, 22) + 1;
        label(total, 15, x, frame.y + (frame.h - 15) / 2 + 2, muted);
        x += displayTextAdvance(total, 15) + 10;
        if (node.isMilestone || node.isFinal)
        {
            const char* mark = node.isFinal ? "決" : "關";
            const UiRect pill{ x, frame.y + (frame.h - 22) / 2, 22, 22 };
            fill(pill, { stageAccent.r, stageAccent.g, stageAccent.b, 50 }, 3);
            outline(pill, { stageAccent.r, stageAccent.g, stageAccent.b, 140 }, 3);
            label(mark, 14, pill.x + 4, pill.y + 4, stageAccent);
            x += 28;
        }
    }
    label(difficulty, 15, x, frame.y + (frame.h - 15) / 2, difficultyColor);
    const int minIconX = x + displayTextAdvance(difficulty, 15) + 8;

    // Right-aligned icon-only enemy counts and rewards; reserve enemy counts first so rewards overflow to +N.
    int rx = frame.x + frame.w - 20;
    icon(Icon::Right, { rx, frame.y + (frame.h - 12) / 2, 12, 12 }, muted);
    rx -= 8;
    if (!roadmap.campaignComplete)
    {
        struct CountBadge
        {
            Icon glyph;
            std::string text;
            int textWidth;
            Color iconColor;
            Color textColor;
        };
        std::vector<CountBadge> counts;
        const auto addCount = [&](Icon glyph, int count, Color iconColor, Color textColor)
        {
            auto text = std::to_string(count);
            const int textWidth = displayTextAdvance(text, 14);
            counts.push_back({ glyph, std::move(text), textWidth, iconColor, textColor });
        };
        if (node.enemyCount > 0)
        {
            addCount(Icon::Character, node.enemyCount, muted, ink);
        }
        if (node.enemyEquipmentCount > 0)
        {
            const auto armed = progressionEnemyArmedTagVisual();
            addCount(armed.icon, node.enemyEquipmentCount, armed.tint, negative);
        }

        int countsWidth = 0;
        for (std::size_t i = 0; i < counts.size(); ++i)
        {
            countsWidth += 21 + counts[i].textWidth + (i > 0 ? 8 : 0);
        }
        const int rewardArea = rx - minIconX - (countsWidth > 0 ? countsWidth + 8 : 0);
        const int rewardCount = static_cast<int>(node.rewards.size());
        constexpr int glyphStep = 26;
        int visibleRewards = rewardCount;
        std::string overflowText;
        int overflowWidth = 0;
        if (rewardCount > 0 && rewardCount * glyphStep - 4 > rewardArea)
        {
            visibleRewards = 0;
            for (int shown = rewardCount - 1; shown >= 0; --shown)
            {
                const auto text = std::format("+{}", rewardCount - shown);
                const int textW = displayTextAdvance(text, 14);
                if (shown * glyphStep + textW <= rewardArea || shown == 0)
                {
                    visibleRewards = shown;
                    overflowText = text;
                    overflowWidth = textW;
                    break;
                }
            }
        }
        if (!overflowText.empty())
        {
            rx -= overflowWidth;
            label(overflowText, 14, rx, frame.y + (frame.h - 14) / 2, muted);
            rx -= 4;
        }
        for (int i = visibleRewards - 1; i >= 0; --i)
        {
            const auto visual = progressionRewardTagVisual(node.rewards[i].kind);
            rx -= 22;
            icon(visual.icon, { rx, frame.y + (frame.h - 22) / 2, 22, 22 }, visual.tint);
            rx -= 4;
        }
        if (!overflowText.empty() || visibleRewards > 0)
        {
            rx -= 4;
        }
        for (auto it = counts.rbegin(); it != counts.rend(); ++it)
        {
            rx -= it->textWidth;
            label(it->text, 14, rx, frame.y + (frame.h - 14) / 2, it->textColor);
            rx -= 21;
            icon(it->glyph, { rx, frame.y + (frame.h - 20) / 2, 20, 20 }, it->iconColor);
            rx -= 8;
        }
    }
}

void ChessPreparationScreen::header()
{
    const auto& cfg = session_.content().balance();
    panel({ 16, 10, bounds().w - 32, 52 });
    stageSummary({ 24, 14, 374, 44 });

    constexpr UiRect economyFrame{ 406, 14, 130, 44 };
    const auto moneyText = std::to_string(observation_.money);
    auto& economy = button("economy", economyFrame, "", openPage(View::Economy),
        { .tooltip = "點擊查看金幣、利息與勝利收入" });
    economy.tooltipBelow = true;
    economy.touchOpenLabel = "查看收入";
    economy.tooltipRows.push_back({ .text = std::format("持有 {} 金", observation_.money),
        .spacingAfter = 4, .tone = PanelTextTone::Heading });
    if (!observation_.campaignComplete && cfg.interestPercent > 0 && observation_.maximumInterestGold > 0)
    {
        economy.tooltipRows.push_back({
            .text = std::format("主線勝利利息 +{} 金（{}%，上限 {} 金）",
                observation_.interestGold, cfg.interestPercent, observation_.maximumInterestGold),
            .tone = PanelTextTone::Effect,
        });
        if (observation_.nextInterestThreshold)
        {
            economy.tooltipRows.push_back({
                .text = std::format("存滿 {} 金可再多領 1 金利息", *observation_.nextInterestThreshold),
                .tone = PanelTextTone::Context,
            });
        }
        else
        {
            economy.tooltipRows.push_back({ .text = "已達利息上限", .tone = PanelTextTone::Context });
        }
    }
    if (cfg.starCostMult == 3)
    {
        economy.tooltipRows.push_back({ .text = "出售 1–3 星棋子全額退金，裝備自動回囊" });
    }
    {
        auto recording = economy.record();
        icon(Icon::Coin, { economyFrame.x + 10, economyFrame.y + 8, 28, 28 });
        label(moneyText, 20, economyFrame.x + 44, economyFrame.y + 11, gold);
        if (!observation_.campaignComplete && observation_.interestGold > 0)
        {
            const auto interest = std::format("+{}", observation_.interestGold);
            label(interest, 14, economyFrame.x + economyFrame.w - 22 - displayTextAdvance(interest, 14),
                economyFrame.y + 15, positive);
        }
        icon(Icon::Right, { economyFrame.x + economyFrame.w - 18, economyFrame.y + 16, 12, 12 }, muted);
    }

    constexpr UiRect levelFrame{ 544, 14, 190, 44 };
    const bool maxLevel = observation_.level >= cfg.maxLevel;
    auto& level = button("level", levelFrame, "", levelAction(levelFrame));
    level.previewsLevel = true;
    {
        auto recording = level.record();
        icon(Icon::Cultivation, { levelFrame.x + 8, levelFrame.y + 9, 26, 26 });
        const int contentX = levelFrame.x + 40;
        const int contentW = levelFrame.w - 62;
        label(std::format("等級 {}", observation_.level + 1), 17, contentX, levelFrame.y + 8, context);
        const auto expText = maxLevel ? std::string("滿級")
            : std::format("{}/{}", observation_.experience, observation_.experienceForNextLevel);
        label(expText, 14, contentX + contentW - displayTextAdvance(expText, 14), levelFrame.y + 10, positive);
        experienceBar({contentX, levelFrame.y + 32, contentW, 4}, observation_, maxLevel);
        icon(Icon::Right, { levelFrame.x + levelFrame.w - 18, levelFrame.y + 16, 12, 12 }, muted);
    }

    fill({ 745, 21, 1, 30 }, { line.r, line.g, line.b, 112 });
    fill({ 1097, 21, 1, 30 }, { line.r, line.g, line.b, 112 });

    auto& talent = button("talent", { 756, 14, 134, 44 }, observation_.talentName, openPage(View::Talent),
        { .icon = Icon::Spark, .iconSize = 26 });
    talent.touchOpenLabel = "查看天賦";
    talent.tooltipRows.push_back({.text = observation_.talentName, .tone = PanelTextTone::Heading});
    talent.tooltipRows.push_back({.text = cfg.talent(observation_.talent).description,
        .wrapping = DisplayTextWrapping::Prose});
    talent.tooltipBelow = true;
    if (chessTalentNeedsAttention(session_.state(), session_.content()))
        talent.attention = chessShopRowOutlineStyle(ChessShopRowEmphasis::Owned).color;

    auto& neigongs = button("neigongs", { 896, 14, 78, 44 }, std::to_string(observation_.obtainedNeigongIds.size()),
        openPage(View::Neigongs), { .icon = Icon::Book, .iconSize = 26 });
    neigongs.tooltipBelow = true;
    neigongs.touchOpenLabel = "查看內功";
    neigongs.tooltipRows.push_back({.text = observation_.obtainedNeigongIds.empty() ? "尚未獲得內功" : "內功 · 自動對全體出戰棋子生效",
        .tone = PanelTextTone::Heading});
    std::string names;
    for (const auto& ng : session_.content().neigong())
        if (session_.state().obtainedNeigongIds.contains(ng.magicId))
        {
            if (!names.empty()) names += "、";
            names += ng.name;
        }
    if (!names.empty()) neigongs.tooltipRows.push_back({.text = std::move(names), .wrapping = DisplayTextWrapping::Prose});

    const int remainingBans = std::max(0, observation_.maximumBanCount - static_cast<int>(observation_.bans.size()));
    const std::string banTooltip = remainingBans
        ? std::format("管理已見角色的永久封禁（括號內為剩餘名額{}）與個別滿星角色的續刷設定",
            cfg.banCountPerLevel > 0 ? std::format(" · 每升級 +{}", cfg.banCountPerLevel) : "")
        : std::format("封禁名額已滿 · 仍可設定滿星角色續刷{}",
            cfg.banCountPerLevel > 0 ? std::format(" · 升級可再 +{}", cfg.banCountPerLevel) : "");
    button("bans", { 980, 14, 106, 44 }, std::format("禁({})", remainingBans), menu(&Controller::showBanManagement),
        {.tooltip = banTooltip,
            .color = remainingBans ? ink : muted, .icon = Icon::Ban, .iconSize = 26}).tooltipBelow = true;

    button("guide", { 1108, 14, 44, 44 }, "", [this]
        {
            clearPointerInteraction();
            guideStep_ = 0;
            rebuild();
        },
        { .tooltip = "重看操作導覽", .icon = Icon::Help, .iconSize = 24 }).tooltipBelow = true;
    button("collapse", { 1158, 14, 44, 44 }, "", resultAction(0),
        { .tooltip = "收起整備，欣賞場景；Q 再次開啟", .icon = Icon::Collapse, .iconSize = 24 }).tooltipBelow = true;
    button("system", { 1208, 14, 44, 44 }, "", menu(&Controller::runSystemMenu),
        { .tooltip = "系統選單 · 含設定與完整遊戲說明", .icon = Icon::Sliders, .iconSize = 24 }).tooltipBelow = true;
}

void ChessPreparationScreen::pieceCard(const ChessSessionPiece& piece, UiRect frame, bool compact)
{
    pieceCards_.push_back({piece, frame, compact});
    const auto* role = session_.content().role(piece.roleId);
    assert(role);
    if (replacementIncomingId_ >= 0)
    {
        auto& card = button(std::format("piece:{}", piece.instanceId), frame, std::nullopt,
            [this, outgoing = piece.instanceId](UiFlow ui)
            {
                movePiece(ui, std::exchange(replacementIncomingId_, -1), outgoing);
            });
        card.setEnabled(piece.deployed && !piece.protagonist);
        return;
    }
    const int tier = session_.content().effectiveTier(piece.roleId, session_.state().backboneConvertedRoleId);
    auto& card = button(std::format("piece:{}", piece.instanceId), frame, std::nullopt,
        [this, id = piece.instanceId] { inspect({.instanceId = id}); },
        {.tooltip = page_.view == View::Equipment ? "選擇" + role->Name + "為裝備持有人" : piece.protagonist
            ? std::format("{} {} · 必出戰、不可出售；拖曳調整站位", role->Name, chessStars(piece.star))
            : std::format("{} {} · {}；{}{}{}", role->Name, chessStars(piece.star), chessPieceCostLabel(role->Cost, tier),
                singleClickMovement_ ? "單擊" : "雙擊", piece.deployed ? "下陣" : "上陣",
                piece.deployed ? "，拖曳排序或與候補交換" : "，拖曳優先上陣，滿員時可交換")});
    card.avatarSource = AvatarSource{
        piece.deployed ? AvatarSource::Kind::Lineup : AvatarSource::Kind::Bench, piece.instanceId, role->HeadID};
    if (!piece.protagonist && page_.view != View::Equipment)
        card.shortcut = [this, id = piece.instanceId](UiFlow ui) { movePiece(ui, id); };
    for (const auto& [equipment, itemFrame] : pieceEquipmentFrames(pieceCards_.back(), frame))
    {
        const auto& item = session_.state().equipmentInventory.at(equipment);
        auto& gear = button(std::format("piece-gear:{}:{}", piece.instanceId, equipment), itemFrame, std::nullopt,
            [this, id = piece.instanceId, equipment, type = equipmentDefinition(session_.content(), item.itemId)->equipType] {
                navigate({.view = View::Equipment, .selection = {.instanceId = id}, .equipmentId = equipment, .equipmentType = type});
                showEquipmentDetails(equipment);
            }, {.tooltip = session_.content().item(item.itemId)->name});
        gear.equipmentId = equipment;
    }
}

std::vector<std::pair<int, UiRect>> ChessPreparationScreen::pieceEquipmentFrames(const PieceCard& card, UiRect frame) const
{
    std::vector<std::pair<int, UiRect>> result;
    const int portraitSize = std::min(card.compact ? 52 : 64, frame.h - 8);
    const int portraitY = frame.y + (frame.h - portraitSize) / 2;
    int itemX = frame.x + frame.w - 28;
    for (int equipment : {card.piece.armorInstanceId, card.piece.weaponInstanceId})
    {
        if (equipment < 0) continue;
        const bool namedBench = card.compact && benchNames_;
        const int itemSize = namedBench ? 20 : 26;
        result.push_back({equipment, {itemX,
            namedBench ? frame.y + 18 : card.compact ? frame.y + frame.h - 28 : portraitY + portraitSize - 28,
            itemSize, itemSize}});
        itemX -= itemSize + 2;
    }
    return result;
}

void ChessPreparationScreen::drawPieceCard(const PieceCard& card, UiRect frame)
{
    const auto& piece = card.piece;
    const bool compact = card.compact;
    const auto* role = session_.content().role(piece.roleId);
    assert(role);
    const int cost = session_.content().effectiveTier(piece.roleId, session_.state().backboneConvertedRoleId);
    const Color tier = chessPieceTierColor(cost);
    const auto key = std::format("piece:{}", piece.instanceId);
    const bool moving = cardMotions_.contains(piece.instanceId) && cardMotions_.at(piece.instanceId).active(Engine::getTicks());
    const auto* control = findControl(key);
    auto state = control->interaction();
    state.hovered = !moving && state.hovered;
    state.selected = page_.selection.instanceId == piece.instanceId;
    controlSurface(frame, state);
    if (replacementIncomingId_ >= 0 && piece.deployed && !piece.protagonist)
        attentionOutline(frame, context, state.hovered || state.focused ? 3 : 1);
    fill({frame.x + 1, frame.y + 3, 3, frame.h - 6}, tier);
    if (Engine::getTicks() < arrivalUntil_ && std::ranges::contains(arrivalIds_, piece.instanceId))
    {
        const uint8_t alpha = static_cast<uint8_t>(40 + 36 * (1 + std::sin(Engine::getTicks() / 110)));
        Color arrival = arrivalMerged_ ? Color{255, 215, 0, alpha} : Color{100, 200, 255, alpha};
        fill({frame.x + 5, frame.y + 2, frame.w - 7, frame.h - 4}, arrival, 4);
    }
    const int portraitSize = std::min(compact ? 52 : 64, frame.h - 8);
    const int portraitY = frame.y + (frame.h - portraitSize) / 2;
    asset("head", role->HeadID, {frame.x + 6, portraitY, portraitSize, portraitSize}, true);
    if (!compact)
    {
        label(role->Name, 18, frame.x + portraitSize + 10, portraitY + 6, ink, frame.w - portraitSize - 16);
        if (piece.protagonist)
        {
            const int discId = piece.protagonist->disciplineId;
            label(discId >= 0 ? comboDefinition(session_.content(), discId).name : "未選本門", 14,
                frame.x + portraitSize + 10, portraitY + 27, discId >= 0 ? context : gold, frame.w - portraitSize - 16);
        }
        else if (cost != role->Cost)
            label(chessPieceCostLabel(role->Cost, cost), 14, frame.x + portraitSize + 10,
                portraitY + 27, tier, frame.w - portraitSize - 16);
        // Keep stars along the bottom edge of the portrait and equipment in the bottom-right so 3-star badges and 2 items never overlap.
        const UiRect stars{ frame.x + 6, portraitY + portraitSize - 16, portraitSize, 18 };
        fill(stars, panelFill, 3);
        Font::getInstance()->draw(chessStars(piece.star), 14, stars.x + (stars.w - piece.star * 14) / 2, stars.y + 1, gold);
    }
    else
    {
        Font::getInstance()->draw(chessStars(piece.star), 14, frame.x + 5, frame.y + 2, gold);
        if (benchNames_)
        {
            const UiRect caption{ frame.x + 4, frame.y + frame.h - 20, frame.w - 8, 20 };
            fill(caption, panelFill, 3);
            label(role->Name, 14, caption.x + 2, caption.y + 2, ink, caption.w - 4);
        }
    }
    for (const auto& [equipment, itemFrame] : pieceEquipmentFrames(card, frame))
    {
        const auto& item = session_.state().equipmentInventory.at(equipment);
        const bool hover = !moving && !touchInput_ && itemFrame.contains(PointerInput::instance().logicalPointerUiPosition());
        if (hover)
        {
            controlSurface(itemFrame, { .hovered = true });
        }
        asset("item", session_.content().itemIconId(item.itemId),
            {itemFrame.x + 1, itemFrame.y + 1, itemFrame.w - 2, itemFrame.h - 2}, true);
    }
    const auto feedback = std::ranges::find(luckFeedback_, piece.instanceId, &LuckFeedback::instanceId);
    if (feedback == luckFeedback_.end() || Engine::getTicks() >= feedback->until) return;
    const double remaining = feedback->until - Engine::getTicks();
    const double progress = 1.0 - remaining / luckFeedbackDurationMs;
    const double opacity = std::min(1.0, remaining / 400.0);
    const Color glow{gold.r, gold.g, gold.b, static_cast<uint8_t>((60 + 30 * std::sin(progress * 18)) * opacity)};
    fill({frame.x + 2, frame.y + 2, frame.w - 4, frame.h - 4}, glow, 4);
    const int badgeX = frame.x + (frame.w - 56) / 2;
    const int badgeY = frame.y + std::max(0, (frame.h - 30) / 2 - static_cast<int>(progress * 16));
    fill({badgeX, badgeY, 56, 28}, {29, 26, 23, static_cast<uint8_t>(230 * opacity)}, 4);
    const Color color{gold.r, gold.g, gold.b, static_cast<uint8_t>(255 * opacity)};
    icon(Icon::Luck, { badgeX + 3, badgeY + 2, 24, 24 }, color);
    Font::getInstance()->draw(std::format("+{}", feedback->stacks), 16, badgeX + 29, badgeY + 6, color);
}

std::map<int, UiRect> ChessPreparationScreen::cardFrames() const
{
    std::map<int, UiRect> frames;
    const auto now = Engine::getTicks();
    for (const auto& card : pieceCards_)
    {
        const auto motion = cardMotions_.find(card.piece.instanceId);
        frames.emplace(card.piece.instanceId, motion == cardMotions_.end() ? card.frame : motion->second.frame(now));
    }
    return frames;
}

void ChessPreparationScreen::animateCardsFrom(const std::map<int, UiRect>& previous)
{
    cardMotions_.clear();
    const auto now = Engine::getTicks();
    for (const auto& card : pieceCards_)
    {
        const auto found = previous.find(card.piece.instanceId);
        if (found == previous.end()) continue;
        const auto& from = found->second;
        const auto& to = card.frame;
        if (from != to)
            cardMotions_.emplace(card.piece.instanceId, ChessPreparationCardMotion{from, to, now});
    }
}

UiAction ChessPreparationScreen::comboAction(int comboId)
{
    return [this, comboId](UiFlow ui) -> UiTask<> {
        co_await showChessComboOverview(ui, {&session_.content(), &session_.state()}, comboId);
        rebuild();
    };
}

std::optional<ChessPreparationScreen::DeploymentHelp> ChessPreparationScreen::roster()
{
    panel(team_);
    panel(bench_);
    const int deployed = observation_.deployedCount;
    const auto& bench = rosterOrder_.bench;
    const int benchSize = session_.content().balance().benchSize;
    const auto deployedLabel = std::format("出戰 {}/", deployed);
    const auto capacityLabel = std::to_string(observation_.maximumDeployment);
    const int capacityX = team_.x + 12 + Font::getTextDrawSize(deployedLabel) * 12;
    const int capacityWidth = Font::getTextDrawSize(capacityLabel) * 12;
    const UiRect counter{team_.x + 6, team_.y + 4, capacityX + capacityWidth - team_.x, 40};
    auto combos = chessPreparationCombos(session_.state(), session_.content());
    std::optional<DeploymentHelp> help;
    if (!observation_.deploymentReadinessReason.empty())
    {
        const int overflow = observation_.deploymentOverflow;
        help.emplace().counter = counter;
        auto& card = help->card;
        card.title = overflow ? "出戰人數超過上限" : "尚未派出棋子";
        card.titleColor = negative;
        if (overflow)
            card.description = std::format("目前出戰 {} 人，上限 {} 人。", deployed, observation_.maximumDeployment);
        card.rows.push_back({.text = chessDeploymentAdvice(overflow, int(bench.size()), benchSize),
            .wrapping = DisplayTextWrapping::Prose});
        const auto target = overflow && !observation_.deploymentBonus ? chessCapacityTarget(combos) : std::nullopt;
        if (target)
        {
            card.rows.push_back({.text = std::format("{} {}/{} · 再 {} 點，出戰上限 +1",
                target->name, target->points, target->required, target->missing()), .spacingBefore = 8, .tone = PanelTextTone::Effect});
            if (!bench.empty())
                card.rows.push_back({.text = "可拖曳候補與出戰棋子互換，湊齊羈絆恢復名額。", .wrapping = DisplayTextWrapping::Prose});
            help->label = std::format("查看{}羈絆", target->name);
            help->open = comboAction(target->id);
        }
    }
    auto& counterControl = button("deployment-info", counter, "", help ? help->preview(counter) : levelAction(counter),
        {.treatment = help ? Treatment::Warning : Treatment::Quiet});
    if (help) counterControl.infoCard = help->card;
    else counterControl.previewsLevel = true;
    {
        auto recording = counterControl.record();
        label(deployedLabel, 24, team_.x + 12, team_.y + 14, help ? negative : gold);
        label(capacityLabel, 24, capacityX, team_.y + 14, help ? negative : observation_.deploymentBonus ? positive : gold);
    }
    std::erase_if(combos, [](const auto& combo) { return !combo.progress.active; });
    const auto previewCombos = [&combos](Control& target, int first) {
        target.tooltipBelow = true;
        std::string active;
        for (const auto& [definition, progress] : combos | std::views::drop(first))
        {
            if (!active.empty()) active += "、";
            active += definition->name + " " + chessCompactComboCount(progress);
        }
        target.tooltipRows.push_back({.text = active.empty() ? "尚無羈絆啟動" : std::move(active),
            .wrapping = DisplayTextWrapping::Prose});
    };
    constexpr int columns = 8;
    constexpr int capacity = columns * 2;
    const UiRect chips{ team_.x + 174, team_.y + 4, team_.w - 186, 80 };
    const int visible = std::min(capacity, static_cast<int>(combos.size()));
    for (int i = 0; i < visible; ++i)
    {
        const auto chip = UiGeometry::gridCell(chips, i, columns, 2, { 4, 0 });
        if (i == capacity - 1 && static_cast<int>(combos.size()) > capacity)
        {
            auto& more = button("combo-overflow", chip, std::format("+{}", combos.size() - i), comboAction(),
                { .icon = Icon::More });
            previewCombos(more, i);
            break;
        }
        const auto& [definition, progress] = combos[i];
        const auto& combo = *definition;
        const bool grantsCapacity = std::ranges::contains(observation_.deploymentBonusSources, combo.name);
        ChessComboBadge badge(combo, progress);
        auto& target = button(std::format("combo-chip:{}", combo.id), chip, "", comboAction(combo.id));
        target.tooltipBelow = true;
        target.tooltipRows = std::move(badge.tooltip);
        auto recording = target.record();
        badge.draw(chip, 22, grantsCapacity);
    }
    auto& allCombos = button("all-combos", { team_.x + 8, team_.y + 44, 150, 40 },
        std::format("啟動 {} ›", combos.size()), comboAction(), { .icon = Icon::Link });
    previewCombos(allCombos, 0);
    if (combos.empty()) label("尚無羈絆啟動", 18, team_.x + 186, team_.y + 18, muted);
    const int slots = std::max(deployed, observation_.maximumDeployment);
    const int columnsPerRow = slots == 11 ? 6 : 5;
    lineupDropArea_ = UiGeometry::inset(team_, 12);
    UiGeometry::takeTop(lineupDropArea_, 76);
    lineupSlots_.clear();
    for (int i = 0; i < slots; ++i)
    {
        auto frame = UiGeometry::gridCell(lineupDropArea_, i, columnsPerRow, slots > columnsPerRow ? 2 : 1, {8, 8});
        lineupSlots_.push_back(frame);
        if (i < deployed) pieceCard(session_.state().roster.at(rosterOrder_.deployed[i]), frame, false);
        else fill(frame, {12, 11, 10, 32}, 4);
    }
    const auto benchLabel = std::format("候補  {}/{}", bench.size(), benchSize);
    if (int(bench.size()) == benchSize)
    {
        const UiRect frame{bench_.x + 6, bench_.y + 4, Font::getTextDrawSize(benchLabel) * 12 + 12, 40};
        ChessInfoCardContent card{"候補已滿", "先騰出候補空位，才能讓棋子下陣。", negative};
        if (deployed)
            card.rows.push_back({.text = "可將出戰棋子拖到候補棋子上交換，或選擇候補棋子，點「替換出戰」。", .wrapping = DisplayTextWrapping::Prose});
        auto& control = button("bench-info", frame, "", chessPreviewAction(frame, card), {.treatment = Treatment::Warning});
        control.infoCard = std::move(card);
        auto recording = control.record();
        label(benchLabel, 24, bench_.x + 12, bench_.y + 14, negative);
    }
    else label(benchLabel, 24, bench_.x + 12, bench_.y + 14, gold);
    button("single-click", { bench_.x + 190, bench_.y + 4, 46, 40 }, "", [this]
        {
            singleClickMovement_ = !singleClickMovement_;
            clicks_.reset();
            auto settings = SystemSettings::getInstance()->snapshot();
            settings.preparationSingleClick = singleClickMovement_;
            SystemSettings::getInstance()->update(settings);
            rebuild();
        },
        { .tooltip = "開啟後單擊上陣或下陣，關閉則單擊查看、雙擊移動。兩種模式都可拖曳上陣或交換", .selected = singleClickMovement_, .icon = Icon::Transfer });
    button("bench-names", {bench_.x + bench_.w - 58, bench_.y + 4, 46, 40}, "", [this] {
        benchNames_ = !benchNames_;
        rebuild();
    }, {.tooltip = benchNames_ ? "隱藏候補姓名" : "顯示候補姓名", .selected = benchNames_, .icon = Icon::Eye});
    pager({bench_.x + bench_.w - 268, bench_.y + 4, 200, 40}, benchPages_, "bench");
    benchDropArea_ = UiGeometry::inset(bench_, 12);
    UiGeometry::takeTop(benchDropArea_, 36);
    for (int slot = 0; slot < benchColumns; ++slot)
    {
        const auto frame = UiGeometry::gridCell(benchDropArea_, slot, benchColumns, 1, {8, 0});
        const int index = benchPages_.first() + slot;
        if (index < benchPages_.end()) pieceCard(session_.state().roster.at(bench[index]), frame, true);
        else fill(frame, {12, 11, 10, 24}, 4);
    }
    return help;
}

void ChessPreparationScreen::shop()
{
    panel(shop_);
    label("商店", 24, shop_.x + 12, shop_.y + 16, gold);
    UiRect pagerFrame{shop_.x + 150, shop_.y + 6, 200, 44};
    if (observation_.legendaryShopUnlocked)
    {
        const UiRect frame{shop_.x + 80, shop_.y + 6, 212, 44};
        auto& legendary = button("legendary-shop", frame,
            std::format("神兵商店 · {} 金", session_.content().balance().legendaryShop.price),
            menu(&Controller::chooseLegendary),
            {.tooltip = "購買傳說裝備", .treatment = Treatment::Action, .color = gold, .icon = Icon::Sword, .iconSize = 24});
        if (!controller_.legendaryShopVisited_)
        {
            const auto blue = chessShopRowOutlineStyle(ChessShopRowEmphasis::Owned).color;
            fill(frame, {blue.r, blue.g, blue.b, 48}, Spacing::controlCorner);
            legendary.attention = blue;
        }
        pagerFrame.x = frame.x + frame.w + Spacing::gap;
    }
    const int cost = observation_.freeShopRefreshAvailable ? 0 : session_.content().balance().refreshCost;
    auto& refresh = button("refresh", { shop_.x + shop_.w - 228, shop_.y + 6, 140, 44 }, cost ? std::format("{} 金", cost) : "免費",
        command({.type = ChessActionType::RefreshShop}, "商店已刷新"),
        {.tooltip = "刷新商店 · 1–4 費優先避開上批未購買的角色", .color = cost > observation_.money ? negative : ink, .icon = Icon::Refresh, .touchConfirmation = true,
            .blockedReason = chessGoldShortfall(cost, observation_.money)});
    if (observation_.freeShopRefreshAvailable)
    {
        refresh.attention = chessShopRowOutlineStyle(ChessShopRowEmphasis::Merge).color;
    }
    button("lock", {shop_.x + shop_.w - 76, shop_.y + 6, 64, 44}, "",
        command({.type = ChessActionType::SetShopLocked, .value = !observation_.shopLocked},
            observation_.shopLocked ? "商店已解鎖" : "商店已鎖定"),
        {.tooltip = observation_.shopLocked ? "解除鎖定 · 下關恢復自動刷新" : "鎖定商店 · 下關保留這批商品",
            .selected = observation_.shopLocked, .icon = Icon::Lock});
    constexpr int capacity = 6;
    const int count = int(observation_.shop.size());
    shopPages_.layout(count, capacity);
    pager(pagerFrame, shopPages_, "shop");
    auto offers = UiGeometry::inset(shop_, 12, 10);
    UiGeometry::takeTop(offers, 42);
    if (count == 0)
    {
        label("目前無可刷新角色，可在頂列「禁」設定滿星角色續刷", 18, offers.x + 12, offers.y + offers.h / 2 - 9, muted, offers.w - 24);
    }
    for (int slot = shopPages_.first(); slot < shopPages_.end(); ++slot)
    {
        const int column = slot - shopPages_.first();
        const auto& offer = observation_.shop[slot];
        const auto frame = UiGeometry::gridCell(offers, column, std::min(capacity, count), 1, {8, 0});
        if (offer.roleId < 0)
        {
            button(std::format("sold:{}", slot), frame, "已招募", { }, { .enabled = false });
            continue;
        }
        const auto* role = session_.content().role(offer.roleId);
        assert(role);
        const auto analysis = queryChessShopSlot(session_.state(), session_.content(), slot);
        const auto emphasis = chessShopRowEmphasis(session_.state(), role->ID);
        const auto emphasisStyle = chessShopRowOutlineStyle(emphasis);
        const bool banned = session_.state().bannedRoleIds.contains(offer.roleId);
        const Color tier = chessPieceTierColor(offer.tier);
        const auto warning = purchaseWarning(analysis.purchaseError, analysis.goldCost, observation_.money);
        auto& offerControl = button(std::format("offer:{}:{}", slot, offer.roleId), { frame.x, frame.y, frame.w, frame.h - 40 }, "", [this, slot, id = offer.roleId] { inspect({.shopSlot = slot, .shopRoleId = id}); },
            {.tooltip = std::format("{} · {} · {}", role->Name, chessPieceCostLabel(role->Cost, offer.tier),
                warning.empty() ? "雙擊購買，或拖曳至出戰／候補" : warning),
                .selected = page_.selection.shopSlot == slot, .treatment = Treatment::Surface});
        offerControl.avatarSource = AvatarSource{AvatarSource::Kind::Shop, slot, role->HeadID};
        offerControl.shortcut = [this, slot](UiFlow ui)
        {
            buy(ui, slot);
        };
        {
            auto recording = offerControl.record();
            asset("head", role->HeadID, { frame.x + 12, frame.y + 2, frame.w - 24, frame.h - 66 }, true);
            if (Save::getInstance()->chessFavorites().contains(role->ID))
                icon(Icon::BookmarkFilled, {frame.x + 7, frame.y + 26, 22, 22}, gold);
            if (offer.tier != role->Cost)
            {
                const UiRect badge{frame.x + 6, frame.y + 6, 62, 19};
                fill(badge, panelFill, 3);
                label(chessPieceCostLabel(role->Cost, offer.tier), 14, badge.x + 3, badge.y + 2, tier, badge.w - 6);
            }
            const int nameWidth = std::min(frame.w - 16, Font::getTextDrawSize(role->Name) * 9);
            label(role->Name, 18, frame.x + (frame.w - nameWidth) / 2, frame.y + frame.h - 62, tier, nameWidth);
            if (emphasis == ChessShopRowEmphasis::Merge)
                icon(Icon::Up, { frame.x + frame.w - 24, frame.y + 5, 18, 18 }, gold);
        }
        shopCards_.push_back({ frame, tier, emphasisStyle, banned });
        buyButton({frame.x, frame.y + frame.h - 40, frame.w, 40}, analysis, true);
    }
}

void ChessPreparationScreen::buyButton(UiRect frame, const ChessShopSlotAnalysis& offer, bool compact)
{
    const auto reason = purchaseWarning(offer.purchaseError, offer.goldCost, observation_.money);
    const auto price = std::format("購買 {} 金", offer.goldCost);
    ChessPreparationButtonOptions options{.tooltip = price,
        .enabled = offer.purchaseError == ChessRuleErrorCode::None || !reason.empty(),
        .treatment = compact ? Treatment::Quiet : Treatment::Action, .blockedReason = reason};
    if (compact)
    {
        options.color = offer.purchaseError == ChessRuleErrorCode::InsufficientGold ? negative : reason.empty() ? gold : muted;
        options.icon = Icon::Coin;
        options.iconSize = 24;
    }
    button(compact ? std::format("buy:{}", offer.slot) : "inspector-buy", frame,
        compact ? std::to_string(offer.goldCost) : reason.empty() ? price : reason,
        [this, slot = offer.slot](UiFlow ui) { buy(ui, slot); }, std::move(options));
}

void ChessPreparationScreen::inspector()
{
    panel(inspector_);
    if (page_.view != View::Piece)
    {
        button("back", {inspector_.x + inspector_.w - 98, inspector_.y + 8, 86, 44}, "返回", backAction(), {.icon = Icon::Left});
    }
    switch (page_.view)
    {
    case View::Piece: pieceInspector(); break;
    case View::Equipment: equipmentInspector(); break;
    case View::Economy:
    case View::Level:
    case View::Talent: informationInspector(); break;
    case View::Neigongs:
    case View::Neigong: neigongInspector(); break;
    }
}

UiAction ChessPreparationScreen::openLesson(int teacherId)
{
    return [this, teacherId](UiFlow ui) -> UiTask<> {
        const auto learned = co_await controller_.chooseProtagonistLesson(ui, teacherId);
        rebuildAfterAction();
        if (!learned.empty())
            showNotice(findControl("talent")->bounds(), "小蝦米習得" + learned, Notice::Gain);
    };
}

bool ChessPreparationScreen::protagonistActions(UiRect frame)
{
    const auto& piece = *chessProtagonistPiece(session_.state());
    const auto& hero = *piece.protagonist;
    const bool canDiscipline = hero.disciplineId < 0;
    const bool canSolo = hero.canToggleSolo(session_.content(), piece.star);
    const bool canLesson = chessProtagonistHasLessonChoice(session_.state(), session_.content());
    const auto lesson = (canDiscipline || canSolo) && canLesson ? UiGeometry::takeRight(frame, (frame.w - 8) / 2, 8) : frame;
    if (canDiscipline)
    {
        std::string names;
        for (int id : session_.content().balance().protagonist().disciplines)
        {
            if (!names.empty()) names += "、";
            names += comboDefinition(session_.content(), id).name;
        }
        button("hero-discipline", frame, "選定本門", menu(&Controller::chooseReward),
            { .tooltip = std::format("從{}中選一個作為本門，選定後不可更改", names),
              .treatment = Treatment::Action, .color = gold, .icon = Icon::Spark, .iconSize = 24 });
    }
    else if (canSolo)
    {
        const bool enabled = hero.soloEnabled();
        button("hero-solo", frame, enabled ? "獨行 · 開" : "獨行 · 關",
            command({.type = ChessActionType::ChooseReward, .rewardId = hero.soloActionId()}),
            { .tooltip = "保留野球拳可加入獨行，學習絕招後退出。費用最高者優先獲得加成。",
              .selected = enabled, .treatment = Treatment::Action, .color = enabled ? positive : gold,
              .icon = Icon::Ultimate, .iconSize = 24 });
    }
    if (canLesson)
    {
        const char* title = hero.normal.teacherRoleId >= 0 ? "拜師學絕招"
            : hero.ultimate.teacherRoleId >= 0 ? "拜師學普攻" : "拜師學藝";
        button("hero-lesson", lesson, title, openLesson(),
            { .tooltip = "向二星以上同伴學習普攻或絕招，各限一次。只替換所選的一招，另一招不變。",
              .treatment = Treatment::Action, .color = gold, .icon = Icon::Cultivation, .iconSize = 24 });
    }
    return canDiscipline || canSolo || canLesson;
}

void ChessPreparationScreen::pieceInspector()
{
    if (replacementIncomingId_ >= 0)
    {
        const int x = inspector_.x + 12, y = inspector_.y + 16, width = inspector_.w - 24;
        const auto& incoming = session_.state().roster.at(replacementIncomingId_);
        const auto* role = session_.content().role(incoming.roleId);
        assert(role);
        label("替換出戰", 24, x, y, gold);
        asset("head", role->HeadID, {x, y + 46, 48, 48}, true);
        label(std::format("換入 {}", role->Name), 20, x + 58, y + 58, ink, width - 58);
        label("點選要換下的棋子", 18, x, y + 112, context, width);
        const int bottom = inspector_.y + inspector_.h - 60;
        button("replace-cancel", {x, bottom, width, 44}, "取消", backAction());
        return;
    }
    const auto* piece = rosterPiece(session_.state(), page_.selection.instanceId);
    const int roleId = piece ? piece->roleId : page_.selection.shopRoleId;
    const auto* role = roleId >= 0 ? session_.content().role(roleId) : nullptr;
    const int x = inspector_.x + 12, y = inspector_.y + 12, width = inspector_.w - 24;
    if (!role)
    {
        const auto& cfg = session_.content().balance();
        const bool maxLevel = observation_.level >= cfg.maxLevel;
        label("檢視器", 24, x, y + 4, gold);
        label("點選棋子查看屬性、武學與羈絆", 17, x, y + 42, muted, width, 2, 4);
        const auto nextCapLevel = maxLevel ? std::nullopt : chessNextDeploymentCapLevel(session_.content(), observation_.level);
        const auto levelTooltip = maxLevel
            ? std::string("查看目前等級與商店階級機率")
            : nextCapLevel
                ? std::format("開啟等級面板購買經驗加快升級，提高高費機率（升至 {} 級可多出戰 1 人）", *nextCapLevel)
                : std::string("開啟等級面板購買經驗，提高高費棋子商店機率");
        button("empty-level", { x, y + 84, width, 48 },
            maxLevel ? std::format("等級 {} · 商店機率", observation_.level + 1)
                : "等級與經驗",
            openPage(View::Level),
            { .tooltip = levelTooltip,
              .treatment = Treatment::Surface, .color = maxLevel ? ink : context,
              .icon = Icon::Cultivation, .iconSize = 26 });
        button("empty-equipment", { x, y + 142, width, 48 }, "裝備行囊", openPage(View::Equipment),
            { .treatment = Treatment::Surface, .icon = Icon::Bag, .iconSize = 26 });
        button("empty-combos", { x, y + 200, width, 48 }, "羈絆一覽", comboAction(),
            { .treatment = Treatment::Surface, .icon = Icon::Link, .iconSize = 26 });

        const auto tips = buildChessPreparationTips(session_.state(), session_.content(), GameUtil::isMobileDevice());
        if (!tips.empty())
        {
            const std::size_t index = tipOffset_ % tips.size();
            const auto& tip = tips[index];
            const PanelTextSourceRow row{
                .text = tip.text,
                .wrapping = DisplayTextWrapping::Prose,
                .highlightValues = true,
            };
            const auto body = layoutPanelText(std::span(&row, 1), width - 30, 16, true);
            const int maxCardH = std::max(120, inspector_.y + inspector_.h - 12 - (y + 266));
            const int cardH = std::clamp(88 + body.height, 134, maxCardH);
            const UiRect card{ x, inspector_.y + inspector_.h - 12 - cardH, width, cardH };
            auto& tipControl = button("prep-tip", card, "", [this, count = tips.size()]
                {
                    tipOffset_ = (tipOffset_ + 1) % count;
                    rebuild("prep-tip");
                },
                { .tooltip = "點擊切換下一條江湖貼士" });
            auto recording = tipControl.record();
            fill(card, quietFill, Spacing::panelCorner);
            outline(card, line, Spacing::panelCorner);
            fill({ card.x + 1, card.y + 4, 3, card.h - 8 }, context, 1);
            icon(Icon::Help, { card.x + 12, card.y + 10, 18, 18 }, context);
            label("江湖貼士", 15, card.x + 36, card.y + 12, context, 120);
            const auto counter = std::format("{} / {}", index + 1, tips.size());
            label(counter, 14, card.x + card.w - 12 - displayTextAdvance(counter, 14), card.y + 12, muted);
            label(tip.title, 17, card.x + 14, card.y + 38, gold, card.w - 28);
            drawChessTermLines(body.lines, card.x + 14, card.y + 62);
            const std::string nextLabel = "下一條 ›";
            label(nextLabel, 14, card.x + card.w - 12 - displayTextAdvance(nextLabel, 14),
                card.y + card.h - 24, muted);
        }
        return;
    }
    const auto character = buildChessCharacterPresentation(
        session_.content(), session_.state(), roleId, piece ? piece->star : 1,
        piece ? piece->instanceId : -1, piece ? ChessCharacterContext::Owned : ChessCharacterContext::Shop);
    const bool showTraining = !page_.character.expanded() && piece && session_.state().talent == ChessTalentId::LateBloomer
        && (!session_.state().lateBloomerSelectionUsed || piece->lateBloomerChosen);
    const bool showApprentice = !page_.character.expanded() && piece && !piece->protagonist
        && chessProtagonistHasLessonChoice(session_.state(), session_.content(), piece->instanceId);
    const int detailWidth = (width - 12) / 2;
    const std::optional<UiRect> navigationFrame = (showTraining || showApprentice)
        ? std::optional(UiRect{ x, inspector_.y + inspector_.h - 120, detailWidth, 44 }) : std::nullopt;
    ChessInspectorActions actions{.body = inspectorBody(), .place = panelButtons(piece),
        .combo = [this](int id) { return comboAction(id); },
        .refresh = [this](std::string focus) { page_.scrollY.reset(); rebuild(std::move(focus)); }, .favoriteChanged = [this] { rebuild(); }};
    if (piece)
    {
        actions.equip = [this, pieceId = piece->instanceId](int slot) {
            const auto& current = session_.state().roster.at(pieceId);
            const int wornId = slot == 0 ? current.weaponInstanceId : current.armorInstanceId;
            navigate({.view = View::Equipment, .selection = page_.selection, .equipmentId = wornId, .equipmentType = slot});
            if (wornId >= 0 && touchInput_ && !hasKeyboardFocus()) showEquipmentDetails(wornId);
        };
        actions.unequip = [this, pieceId = piece->instanceId](int slot) -> UiAction {
            const auto& current = session_.state().roster.at(pieceId);
            const int wornId = slot == 0 ? current.weaponInstanceId : current.armorInstanceId;
            return equip(wornId, -1);
        };
    }
    page_.character.layout(character, {inspector_.x, inspector_.y, inspector_.w, inspector_.h - 64},
        std::format("character:{}", roleId), actions, navigationFrame);
    const int bottom = inspector_.y + inspector_.h - 64;
    if (piece)
    {
        if (showTraining)
        {
            const int wins = session_.content().balance().talent(ChessTalentId::LateBloomer).evolutionWins;
            const auto label = !piece->lateBloomerChosen ? std::string("晚成培養")
                : piece->star == 4 ? std::string("已突破四星")
                : std::format("培養 {}/{}", std::min(piece->fightsWon, wins), wins);
            button("late-bloomer", { x + detailWidth + 12, bottom - 56, width - detailWidth - 12, 44 }, label,
                [this, id = piece->instanceId](UiFlow ui) { return train(ui, id); },
                { .tooltip = chessLateBloomerSelectionDescription(session_.content(), *piece), .enabled = !piece->lateBloomerChosen, .treatment = Treatment::Action });
        }
        else if (showApprentice)
        {
            button("protagonist-apprentice", { x + detailWidth + 12, bottom - 56, width - detailWidth - 12, 44 }, "拜師學藝",
                openLesson(piece->instanceId),
                { .tooltip = std::format("小蝦米向{}學一招，從可傳承的羈絆中選一個。沒有可選羈絆時只學招式。師父不會離隊。", role->Name),
                    .treatment = Treatment::Action, .color = gold, .icon = Icon::Cultivation, .iconSize = 22 });
        }
        if (piece->protagonist)
        {
            const auto& hero = *piece->protagonist;
            if (protagonistActions({x, bottom, width, 52})) return;
            if (hero.normal.teacherRoleId < 0 || hero.ultimate.teacherRoleId < 0)
            {
                button("hero-status", { x, bottom, width, 52 }, "需二星同伴方能拜師", {},
                    { .tooltip = "小蝦米必出戰、不可出售；持有任一二星以上同伴（含候補）即可拜師學習普攻或絕招",
                        .enabled = false, .color = muted });
            }
            else if (piece->star == 2)
            {
                const auto companions = chessProtagonistCompanionRoleIds(session_.state(), session_.content()).size();
                const bool ready = observation_.deploymentReadinessReason.empty();
                button("hero-trial", { x, bottom, width, 52 }, std::format("五絕論劍 · 同門 {}/2", companions),
                    menu(&Controller::chooseChallenge),
                    { .tooltip = "與兩名不同本門原生成員出戰並戰勝五絕論劍即可突破三星",
                        .enabled = ready, .treatment = Treatment::Action,
                        .color = companions >= 2 ? positive : gold, .icon = Icon::Expedition, .iconSize = 24 });
            }
            else
            {
                button("hero-status", { x, bottom, width, 52 },
                    piece->star < 2 ? "必出戰 · 第 3 關升二星" : "必出戰 · 不可出售", {},
                    { .tooltip = "小蝦米固定出戰、不可出售；個人勝場成長加倍", .enabled = false, .color = muted });
            }
            return;
        }
        const int price = ChessManagementRules::pieceValue(session_.state(), session_.content(), piece->roleId, piece->star);
        const int actionWidth = piece->deployed ? width - 136 : (width - 16) / 3;
        const auto move = chessPreparationDeployment(session_.state(), piece->instanceId);
        const auto error = ChessManagementRules::validate(session_.state(), session_.content(), move);
        button("deployment", { x, bottom, actionWidth, 52 }, piece->deployed ? "下陣" : "上陣",
            command(move, piece->deployed ? "棋子已撤回候補" : "棋子已上陣"),
            {.tooltip = piece->deployed ? "下陣" : "上陣", .treatment = Treatment::Action, .blockedReason = movementWarning(error)});
        if (!piece->deployed)
        {
            const auto replaceable = std::ranges::find_if(rosterOrder_.deployed, [&](int id) {
                return !session_.state().roster.at(id).protagonist;
            });
            const bool canReplace = replaceable != rosterOrder_.deployed.end();
            button("replace", { x + actionWidth + 8, bottom, actionWidth, 52 }, "替換出戰",
                [this, id = piece->instanceId, target = canReplace ? *replaceable : -1]
                {
                    replacementIncomingId_ = id;
                    clicks_.reset();
                    rebuild(std::format("piece:{}", target));
                },
                { .tooltip = "選擇一名可下陣的出戰棋子替換",
                    .enabled = canReplace, .treatment = Treatment::Action,
                    .blockedReason = !canReplace && observation_.deployedCount > 0 ? "小蝦米不可替換下陣" : "" });
        }
        const int sellX = piece->deployed ? x + width - 124 : x + 2 * (actionWidth + 8);
        button(std::format("sell:{}", piece->instanceId), {sellX, bottom, x + width - sellX, 52}, std::format("出售 {}金", price),
            command({.type = ChessActionType::SellChess, .chessInstanceId = piece->instanceId}, "棋子已出售，裝備已回到行囊"),
            {.tooltip = "再點一次出售，裝備回到行囊", .treatment = Treatment::Action,
                .confirmationLabel = std::format("確認 {}金", price)});
    }
    else
    {
        const auto analysis = queryChessShopSlot(session_.state(), session_.content(), page_.selection.shopSlot);
        buyButton({x + 116, bottom, width - 116, 52}, analysis, false);
        const ChessAction action{.type = ChessActionType::AddBan, .roleId = roleId};
        const auto error = ChessManagementRules::validate(session_.state(), session_.content(), action);
        const bool full = error == ChessRuleErrorCode::BanLimitReached;
        const bool banned = error == ChessRuleErrorCode::RoleAlreadyBanned;
        button(std::format("inspector-ban:{}", roleId), { x, bottom, 108, 52 },
            banned ? "已封禁" : full ? "名額已滿" : "封禁", command(action),
            {.tooltip = banned ? "本局已封禁此角色" : full ? "封禁" : "再點一次永久封禁",
                .enabled = error == ChessRuleErrorCode::None || full,
                .treatment = Treatment::Action, .confirmationLabel = "確認封禁", .blockedReason = full ? "封禁名額已滿" : ""});
    }
}

ChessPanelPlacement ChessPreparationScreen::panelButtons(const ChessSessionPiece* piece)
{
    return [this, piece](std::string key, UiRect frame, std::optional<std::string> label,
        UiAction action, ChessPanelButtonOptions item) -> Control& {
        const bool bookmark = item.icon == Icon::Bookmark || item.icon == Icon::BookmarkFilled;
        auto& target = button(std::move(key), frame, std::move(label), std::move(action),
            {.tooltip = std::move(item.tooltip), .enabled = item.enabled, .selected = item.selected,
                .treatment = item.action || bookmark ? Treatment::Action : Treatment::Quiet,
                .color = bookmark && item.selected ? gold : ink, .icon = item.icon, .iconSize = bookmark ? 20 : 36});
        if (item.equipmentSlot)
            target.equipmentId = *item.equipmentSlot == 0 ? piece->weaponInstanceId : piece->armorInstanceId;
        return target;
    };
}

void ChessPreparationScreen::pager(UiRect frame, UiPages& pages, const std::string& key)
{
    drawChessPager(frame, pages, key, panelButtons(), [this](std::string focus) { rebuild(std::move(focus)); });
}

ChessInspectorBody& ChessPreparationScreen::inspectorBody()
{
    auto* body = controls_->addChild<ChessInspectorBody>();
    inspectorScroll_ = body;
    return *body;
}

struct ChessPreparationScreen::InspectorGrid : UiChoiceList
{
    struct Item
    {
        int id, image;
        std::string name;
        Color tier;
        int wearer = -1;
    };

    InspectorGrid(ChessPreparationScreen& screen, UiRect frame, std::vector<Item> items)
        : screen(screen), items(std::move(items)), gear(screen.page_.view == View::Equipment)
    {
        const int columns = gear ? 3 : 1, gap = gear ? 6 : 8;
        const int step = gear ? (frame.h + gap) / 4 : 64;
        const int count = int(this->items.size());
        if ((count + columns - 1) / columns * step - gap > frame.h) frame.w -= gutter;
        layoutChoices(frame, count, step, columns, {gap, gap});
        const auto& page = screen.page_;
        const int id = gear ? page.equipmentId : page.neigongId;
        auto it = std::ranges::find(this->items, id, &Item::id);
        if (it != this->items.end()) select(int(it - this->items.begin()));
        onClick([this] {
            const int id = this->items[selected()].id;
            auto& host = this->screen;
            host.page_.scrollY = offset().y;
            host.confirmation_.reset();
            if (gear)
            {
                host.page_.equipmentId = id;
                host.rebuild("inspector-scroll");
                host.showEquipmentDetails(id, false);
            }
            else
            {
                host.page_.neigongId = id;
                host.navigate({.view = View::Neigong, .selection = host.page_.selection, .neigongId = id});
            }
        });
    }

    ChessInfoCardContent neigongInfo(int id) const
    {
        const auto& ng = neigongDefinition(screen.session_.content(), id);
        return {ng.name, "對所有成員自動生效", chessRewardTierColor(ng.tier),
            panelTextRowsForEffectDescription(describeGameplayEffects(ng.effects, EffectDescriptionStyle::Full))};
    }

    void onItemTap(int index, const PointerEvent& event) override
    {
        screen.touchInput_ = event.source == PointerSource::Touch || GameUtil::isMobileDevice();
        const auto& item = items[index];
        const int target = screen.page_.selection.instanceId;
        const auto before = offset();
        if (gear)
        {
            const auto key = std::format("equipment:{}:{}", target, item.id);
            auto& clicks = screen.clicks_;
            if (clicks.key != key) clicks.reset();
            if (target >= 0 && item.wearer != target
                && clicks.releaseInGrid(key, before.y, event.clicks, event.timestamp, screen.touchInput_))
            {
                activate(screen.equip(item.id, target));
                return;
            }
        }
        UiChoiceList::onItemTap(index, event);
        // Selecting a partially visible tile must not move it between taps.
        if (gear && screen.touchInput_) scrollBy(before - offset());
    }

    bool onNavigate(UiNavigation nav) override
    {
        if (!nav.dy() && !(gear && nav.dx()) && !nav.isScrollKey()) return false;
        const int before = selected();
        UiChoiceList::onNavigate(nav);
        return selected() != before || nav.isScrollKey();
    }

    void layout() override
    {
        if (screen.popoverShield_->getVisible() || screen.equipmentPopover_->touchDetails()) return;
        const int hover = hasKeyboardFocus() ? selected() : !screen.touchInput_ && pointerOver() && !hasPointerCapture()
            ? indexAt(PointerInput::instance().logicalPointerUiPosition()) : -1;
        if (std::exchange(hovered, hover) == hover) return;
        onHover([this] {
            if (hovered < 0) screen.clearPreview();
            else if (gear) screen.previewEquipment(items[hovered].id, screen.inspector_);
            else
            {
                screen.clearPreview();
                screen.tooltip_ = Tooltip{.frame = itemFrame(hovered), .card = neigongInfo(items[hovered].id)};
            }
        }, std::chrono::milliseconds(140));
    }

    void draw() override
    {
        drawItems(selected(), [&](int index, UiRect frame, ControlState state) {
            const auto& item = items[index];
            state.selected = gear ? item.id == screen.page_.equipmentId : item.id == screen.page_.neigongId;
            controlSurface(frame, state);
            if (!gear)
            {
                asset("chess-magic-icons", item.image, {frame.x + 6, frame.y + 4, 44, 46}, true);
                label(item.name, 18, frame.x + 62, frame.y + 18, item.tier, frame.w - 96);
                icon(Icon::Right, {frame.x + frame.w - 26, frame.y + 20, 16, 16}, muted);
                return;
            }
            asset("item", item.image, {frame.x + 8, frame.y + 4, frame.w - 16, 28}, true);
            label(item.name, 16, frame.x + 4, frame.y + 34, item.tier, frame.w - 8);
            fill({frame.x + 2, frame.y + 6, 2, frame.h - 12}, item.tier);
            if (item.wearer >= 0)
            {
                const bool onTarget = item.wearer == screen.page_.selection.instanceId;
                label(onTarget ? "已" : "裝", 16, frame.x + frame.w - 19, frame.y + 5, onTarget ? gold : context);
            }
        });
    }

    ChessPreparationScreen& screen;
    std::vector<Item> items;
    bool gear;
    int hovered = -1;
};

void ChessPreparationScreen::equipmentInspector()
{
    auto body = UiGeometry::inset(inspector_, 12);
    const auto equipFrame = UiGeometry::takeBottom(body, 52);
    const auto identity = UiGeometry::takeTop(body, 76, 12);
    const int x = identity.x, y = identity.y, width = identity.w;

    button("equipment-catalog", { x + width - 144, y - 4, 52, 44 }, "", menu(&Controller::showEquipmentInventory),
        { .tooltip = "裝備圖鑑／神兵商店", .icon = Icon::More });
    const auto* target = rosterPiece(session_.state(), page_.selection.instanceId);
    if (target)
    {
        const auto* role = session_.content().role(target->roleId);
        asset("head", role->HeadID, {x, y + 40, 40, 44}, true);
        label("為" + role->Name + "選擇" + chessEquipmentTypeName(page_.equipmentType), 20, x + 48, y + 54, ink, width - 52);
    }
    else label("點選出戰或候補棋子，選擇持有人", 20, x, y + 52, muted, width);
    const auto filters = UiGeometry::takeTop(body, 44, 8);
    for (int type = 0; type < 2; ++type)
        button(std::format("gear-filter:{}", type), UiGeometry::gridCell(filters, type, 2, 1, { 8, 0 }), chessEquipmentTypeName(type), [this, type]
            {
                page_.equipmentType = type;
                page_.equipmentId = -1;
                page_.equipmentOrder.clear();
                page_.scrollY.reset();
                rebuild();
            },
            { .selected = page_.equipmentType == type });
    auto inventory = chessEquipmentRows(session_.state(), session_.content(), page_.equipmentType);
    // Keep each tile under the same finger when ownership changes. New items join at the end.
    auto& order = page_.equipmentOrder;
    for (const auto& row : inventory) order.try_emplace(row.instanceId(), int(order.size()));
    std::ranges::sort(inventory, {}, [&](const auto& row) { return order.at(row.instanceId()); });
    label(std::format("裝備 · {} 件", inventory.size()), 24, x, y + 8, gold, width - 150);
    // Keep the item details and replacement hint above the fixed equipment actions.
    const auto grid = UiGeometry::takeTop(body, body.h - 92, 12);
    if (inventory.empty())
    {
        label(std::format("尚無{}；可從關卡獎勵或神兵商店取得，再回到這裡裝備", chessEquipmentTypeName(page_.equipmentType)), 20,
            x, grid.y + 16, muted, width, 4);
        return;
    }
    if (std::ranges::find(inventory, page_.equipmentId, &ChessEquipmentRow::instanceId) == inventory.end())
        page_.equipmentId = inventory.front().instanceId();
    std::vector<InspectorGrid::Item> items;
    for (const auto& row : inventory)
    {
        const auto* item = session_.content().item(row.instance->itemId);
        items.push_back({row.instanceId(), item->iconId, item->name, chessRewardTierColor(row.definition->tier),
            row.instance->assignedChessInstanceId});
    }
    inspectorScroll_ = controls_->addChild<InspectorGrid>(*this, grid, std::move(items));
    const auto* equipment = equipmentInstance(session_.state(), page_.equipmentId);
    if (equipment)
    {
        const auto details = UiGeometry::takeTop(body, 52, 4);
        const auto metadata = chessEquipmentMetadata(session_.content(), equipment->itemId);
        auto& effects = button("equipment-effects", details, "", [this] { showEquipmentDetails(page_.equipmentId); },
            {.tooltip = "完整效果與專屬加成"});
        effects.equipmentId = page_.equipmentId;
        const auto* wearer = rosterPiece(session_.state(), equipment->assignedChessInstanceId);
        {
            auto recording = effects.record();
            label(metadata.name, 20, x, details.y + 4, chessRewardTierColor(metadata.tier), width - 36);
            icon(Icon::Right, { x + width - 24, details.y + 18, 16, 16 }, muted);
            icon(wearer ? Icon::Link : Icon::Bag, {x, details.y + 30, 16, 16}, muted);
            label(wearer ? session_.content().role(wearer->roleId)->Name : "行囊", 17, x + 24, details.y + 30, muted, width - 60);
        }
        if (target && body.h >= 20)
        {
            const int oldId = page_.equipmentType == 0 ? target->weaponInstanceId : target->armorInstanceId;
            if (oldId >= 0 && oldId != page_.equipmentId)
                label("替下：" + chessItemDisplayName(session_.content(), session_.state().equipmentInventory.at(oldId).itemId), 16,
                    x, std::min(body.y, equipFrame.y - 22), muted, width);
        }
        const bool equipped = wearer && target && wearer->instanceId == target->instanceId;
        if (!wearer)
        {
            button("equip", equipFrame, target ? std::format("裝備給{}", session_.content().role(target->roleId)->Name) : "先選擇持有人",
                equip(page_.equipmentId, page_.selection.instanceId),
                { .tooltip = target ? "裝備給所選棋子（雙擊裝備格也可直接穿戴，隨時免費更換）" : "", .enabled = target != nullptr, .treatment = Treatment::Action });
        }
        else if (equipped || !target)
        {
            button("unequip", equipFrame, "卸回行囊",
                equip(page_.equipmentId, -1),
                { .tooltip = std::format("從{}卸下並放回行囊", session_.content().role(wearer->roleId)->Name),
                    .treatment = Treatment::Action, .icon = Icon::Bag, .iconSize = 24 });
        }
        else
        {
            const int unequipWidth = std::max(96, (equipFrame.w - 8) * 34 / 100);
            const UiRect transferFrame{ equipFrame.x, equipFrame.y, equipFrame.w - unequipWidth - 8, equipFrame.h };
            const UiRect unequipFrame{ transferFrame.x + transferFrame.w + 8, equipFrame.y, unequipWidth, equipFrame.h };
            button("equip", transferFrame, std::format("轉交給{}", session_.content().role(target->roleId)->Name),
                equip(page_.equipmentId, page_.selection.instanceId),
                { .tooltip = "轉交給所選棋子", .treatment = Treatment::Action });
            button("unequip", unequipFrame, "卸下",
                equip(page_.equipmentId, -1),
                { .tooltip = std::format("從{}卸下並放回行囊", session_.content().role(wearer->roleId)->Name),
                    .treatment = Treatment::Surface, .icon = Icon::Bag, .iconSize = 22 });
        }
    }
}

void ChessPreparationScreen::informationInspector()
{
    const int x = inspector_.x + 12, y = inspector_.y + 12, width = inspector_.w - 24;
    const auto& cfg = session_.content().balance();
    const auto fact = [&](const std::string& name, const std::string& value, int top, Color color) {
        label(name, 17, x, top, muted, width / 2);
        label(value, 19, x + width / 2, top, color, width / 2);
    };
    const auto divider = [&](int top) { fill({x, top, width, 1}, ChessUiStyle::line); };
    if (page_.view == View::Economy)
    {
        label("金幣與利息", 22, x, y + 8, gold, width - 88);
        label("目前金幣", 18, x, y + 58, muted);
        icon(Icon::Coin, {x, y + 84, 28, 28}, gold);
        label(std::to_string(observation_.money), 32, x + 40, y + 80, gold);
        divider(y + 124);
        label("利息", 24, x, y + 140, gold);
        fact("本輪利息", std::format("+{} 金", observation_.interestGold), y + 174, gold);
        fact("計算比例", std::format("{}% · 上限 {} 金", cfg.interestPercent, observation_.maximumInterestGold), y + 206, muted);
        if (observation_.nextInterestThreshold)
        {
            fact("下一檔存款", std::format("{} 金", *observation_.nextInterestThreshold), y + 238, gold);
            fact("還需保留", std::format("{} 金", *observation_.nextInterestThreshold - observation_.money), y + 270, context);
        }
        else label(cfg.interestPercent > 0 ? "已達利息上限" : "本難度不計利息", 20, x, y + 242, muted, width);
        divider(y + 306);
        label("預計勝利收入", 24, x, y + 322, gold);
        fact("基本獎勵", std::format("+{} 金", observation_.projectedBaseVictoryGold), y + 356, gold);
        fact("利息", std::format("+{} 金", observation_.interestGold), y + 388, gold);
        divider(y + 420);
        fact("合計", std::format("+{} 金", observation_.projectedVictoryIncome), y + 436, positive);
        if (cfg.interestPercent > 0 || cfg.starCostMult == 3)
        {
            divider(y + 474);
            int noteY = y + 488;
            if (cfg.interestPercent > 0)
            {
                label("利息僅於主線勝利結算，遠征不計利息", 15, x, noteY, muted, width);
                noteY += 22;
            }
            if (cfg.starCostMult == 3)
            {
                label("出售 1–3 星棋子原價退金，裝備自動回囊", 15, x, noteY, muted, width);
            }
        }
        return;
    }
    if (page_.view == View::Level)
    {
        const bool canLevel = observation_.level < cfg.maxLevel;
        const int buyBtnTop = inspector_.y + inspector_.h - 60;
        const auto deployment = canLevel
            ? std::optional{buildChessBuyExpDeploymentPreview(session_.state(), session_.content())}
            : std::nullopt;
        const auto nextCapLevel = canLevel ? chessNextDeploymentCapLevel(session_.content(), observation_.level) : std::nullopt;
        label("等級與經驗", 22, x, y + 6, gold, width - 88);
        label(std::format("等級 {}", observation_.level + 1), 26, x, y + 52, context);
        label(canLevel ? std::format("經驗 {} / {}", observation_.experience, observation_.experienceForNextLevel) : "已達最高等級", 17,
            x, y + 88, context, width);
        divider(y + 116);
        fact("出戰上限", std::format("{} + {} = {} 名", observation_.baseDeployment, observation_.deploymentBonus, observation_.maximumDeployment), y + 130, positive);
        if (deployment)
        {
            fact("下一級出戰", std::format("{} 名", deployment->next.value_or(deployment->current)), y + 162, positive);
        }
        label("商店階級機率", 22, x, y + 204, gold);
        label("階級", 17, x, y + 238, muted);
        label("目前", 17, x + 112, y + 238, muted);
        label(canLevel ? "下一級" : "已滿級", 17, x + 222, y + 238, muted);
        const int tableTop = y + 266;
        const int noteReserve = 56;
        const int availableHeight = (canLevel ? buyBtnTop - noteReserve : inspector_.y + inspector_.h - noteReserve) - tableTop;
        const int rowStep = std::clamp(availableHeight / 5, 24, 30);
        const auto currentOdds = queryChessShopOdds(session_.state(), session_.content(), observation_.level);
        const auto nextOdds = canLevel
            ? std::optional{queryChessShopOdds(session_.state(), session_.content(), observation_.level + 1)}
            : std::nullopt;
        const auto percent = [](const ChessShopTierOddsAnalysis& tier) {
            const double value = tier.probability * 100;
            return std::format("{:.1f}%", value);
        };
        for (int tier = 0; tier < 5; ++tier)
        {
            const auto color = chessPieceTierColor(tier + 1);
            const int top = tableTop + tier * rowStep;
            label(std::format("{}費", tier + 1), 18, x, top, color);
            label(percent(currentOdds.tiers[tier]), 18, x + 112, top, color);
            label(nextOdds ? percent(nextOdds->tiers[tier]) : "—", 18, x + 222, top, canLevel ? color : muted);
        }
        const int notesTop = tableTop + 5 * rowStep + 8;
        divider(notesTop);
        label(cfg.bossInterval > 0
                ? std::format("主線勝利 +{} 經驗 · 強敵勝利 +{} 經驗", cfg.battleExp, cfg.bossBattleExp)
                : std::format("主線勝利 +{} 經驗", cfg.battleExp),
            15, x, notesTop + 10, muted, width);
        const std::string levelNote = !canLevel ? "已達最高等級，可將金幣留給刷新與裝備"
            : cfg.banCountPerLevel > 0 ? std::format("每升一級同時增加 {} 個封禁名額", cfg.banCountPerLevel)
            : deployment && deployment->next ? "升至下一級立即增加出戰上限與高費機率"
            : nextCapLevel ? std::format("升至 {} 級可多出戰 1 人，升級並提高高費機率", *nextCapLevel)
            : "升級提高高費棋子商店機率";
        label(levelNote, 15, x, notesTop + 32, canLevel ? context : muted, width);
        if (canLevel)
        {
            const std::string buyTooltip = deployment && deployment->next
                ? std::format("購買經驗，升至 {} 級可多出戰 1 人並提高高費機率", observation_.level + 2)
                : nextCapLevel
                    ? std::format("購買經驗加快升級，提高高費機率（升至 {} 級可多出戰 1 人）", *nextCapLevel)
                    : "購買經驗升級，提高高費棋子商店機率";
            button("experience", { x, buyBtnTop, width, 48 }, experiencePrice(cfg),
                command({.type = ChessActionType::BuyExp}, "已購買經驗"),
                {.tooltip = buyTooltip, .treatment = Treatment::Action,
                    .color = cfg.buyExpCost > observation_.money ? negative : gold,
                    .icon = Icon::Cultivation,
                    .blockedReason = chessGoldShortfall(cfg.buyExpCost, observation_.money)});
        }
        return;
    }
    if (page_.view == View::Talent)
    {
        auto* renderer = UIRenderer::getInstance();
        const auto& content = session_.content();
        const auto& state = session_.state();
        const UiRect thumb{x, y + 4, 48, 48};
        renderer->fillRoundedRect(detailFill, thumb.x, thumb.y, thumb.w, thumb.h, Spacing::controlCorner);
        asset("chess-talents", static_cast<int>(observation_.talent), {thumb.x + 1, thumb.y + 1, thumb.w - 2, thumb.h - 2});
        renderer->drawRoundedRect({gold.r, gold.g, gold.b, 130}, thumb.x, thumb.y, thumb.w, thumb.h, Spacing::controlCorner);

        label(observation_.talentName, 22, x + 58, y + 4, gold, width - 154);
        label(chessTalentTagline(observation_.talent), 14, x + 58, y + 32, muted, width - 154);

        // Live run status banner tailored to the active talent.
        std::string statusText;
        Color statusColor = context;
        const bool shopUnlocked = observation_.legendaryShopUnlocked;
        const bool canChoose = chessAllianceChoiceAvailable(state, content);
        const UiRect actionFrame{x, inspector_.y + inspector_.h - 64, width, 52};
        const bool hasHeroActions = observation_.talent == ChessTalentId::Protagonist && protagonistActions(actionFrame);
        switch (observation_.talent)
        {
        case ChessTalentId::DivineArms:
            if (shopUnlocked)
            {
                statusText = std::format("神兵商店已開放 · 每件 {} 金", cfg.legendaryShop.price);
                statusColor = gold;
            }
            else if (cfg.legendaryShop.unlockFight > 0)
            {
                statusText = std::format("神兵商店 · 第 {} 關後開放", cfg.legendaryShop.unlockFight);
                statusColor = muted;
            }
            break;
        case ChessTalentId::LateBloomer:
        {
            const auto& def = cfg.talent(ChessTalentId::LateBloomer);
            const ChessSessionPiece* chosen = nullptr;
            for (const auto& [_, piece] : state.roster)
                if (piece.lateBloomerChosen) { chosen = &piece; break; }
            if (chosen)
            {
                const auto& name = content.role(chosen->roleId)->Name;
                if (chosen->star >= 4)
                {
                    statusText = std::format("已突破四星 · {}", name);
                    statusColor = positive;
                }
                else
                {
                    statusText = std::format("培養中 · {}（{}★ · {}/{}勝）", name, chosen->star, chosen->fightsWon, def.evolutionWins);
                    statusColor = context;
                }
            }
            else if (state.lateBloomerSelectionUsed)
            {
                statusText = "培養對象已離隊";
                statusColor = muted;
            }
            else
            {
                statusText = "尚未選定 · 點選持有棋子設定培養";
                statusColor = gold;
            }
            break;
        }
        case ChessTalentId::Gambler:
        {
            const int cutoff = cfg.talent(ChessTalentId::Gambler).luckLastFight;
            const int currentFight = state.fight + 1;
            if (currentFight <= cutoff)
                statusText = std::format("賭運累積中 · 第 {} / {} 關", currentFight, cutoff);
            else
            {
                statusText = std::format("賭運累積已截止（前 {} 關）", cutoff);
                statusColor = muted;
            }
            break;
        }
        case ChessTalentId::Backbone:
        {
            const int id = observation_.backboneConvertedRoleId;
            if (id < 0)
            {
                statusText = "已維持原棋池";
                statusColor = muted;
            }
            else
                statusText = std::format("已轉費 · {}  {}→{}費",
                    content.role(id)->Name, content.role(id)->Cost, content.effectiveTier(id, id));
            break;
        }
        case ChessTalentId::Alliance:
        {
            const int id = observation_.selectedTalentComboId;
            if (id < 0)
            {
                statusText = "尚未選擇加點羈絆";
                statusColor = gold;
            }
            else
                statusText = "已加點 · " + comboDefinition(content, id).name;
            break;
        }
        case ChessTalentId::Protagonist:
        {
            const auto& piece = *chessProtagonistPiece(state);
            if (chessProtagonistHasDisciplineChoice(state))
            {
                statusText = "尚未選定本門";
                statusColor = gold;
                break;
            }
            const auto& name = comboDefinition(content, piece.protagonist->disciplineId).name;
            if (piece.star == 1)
                statusText = std::format("本門{}　通過第 3 關升二星", name);
            else if (piece.star == 2)
            {
                const auto count = chessProtagonistCompanionRoleIds(state, content).size();
                statusText = std::format("本門{}　五絕論劍同門 {}/2", name, count);
                if (count >= 2) statusColor = positive;
            }
            else
            {
                statusText = std::format("本門{}　已突破三星", name);
                statusColor = positive;
            }
            break;
        }
        }

        int bodyTop = y + 60;
        if (!statusText.empty())
        {
            const UiRect bar{x, bodyTop, width, 32};
            renderer->fillRoundedRect({statusColor.r, statusColor.g, statusColor.b, 24},
                bar.x, bar.y, bar.w, bar.h, Spacing::controlCorner);
            renderer->drawRoundedRect({statusColor.r, statusColor.g, statusColor.b, 70},
                bar.x, bar.y, bar.w, bar.h, Spacing::controlCorner);
            label(statusText, 15, bar.x + 10, bar.y + 8, statusColor, bar.w - 20);
            bodyTop += 40;
        }

        const auto presentation = buildChessTalentPresentation(cfg, observation_.talent);
        const int actionReserve = (canChoose || hasHeroActions) ? 64 : 0;
        const int tableBottom = inspector_.y + inspector_.h - 12 - actionReserve;
        UiRect table{x, bodyTop, width, std::max(80, tableBottom - bodyTop)};
        ChessTalentTable facts(presentation, width, Type::body);
        if (facts.height > table.h)
        {
            facts = ChessTalentTable(presentation, table.w - UiScrollArea::gutter, Type::body);
            const int height = facts.height;
            inspectorBody().setContent(table, height, [facts = std::move(facts)](ChessTextArea& area) {
                const auto clip = area.clipContent();
                facts.draw(area.viewport().x, area.viewport().y - int(area.offset().y));
            });
        }
        else facts.draw(x, table.y);
        if (canChoose)
            button("talent-combo", actionFrame, "選擇加點羈絆", menu(&Controller::chooseReward),
                { .tooltip = "選定後永久生效，無法更換", .treatment = Treatment::Action, .color = gold, .icon = Icon::Spark });
    }
}

void ChessPreparationScreen::neigongInspector()
{
    const int x = inspector_.x + 12, y = inspector_.y + 12, width = inspector_.w - 24;
    std::vector<PanelTextSourceRow> rows;
    if (page_.view == View::Neigongs)
    {
        label("已獲得內功", 24, x, y + 8, gold);
        std::vector<InspectorGrid::Item> items;
        for (const auto& ng : session_.content().neigong())
            if (session_.state().obtainedNeigongIds.contains(ng.magicId))
                items.push_back({ng.magicId, ng.iconId, ng.name, chessRewardTierColor(ng.tier)});
        if (items.empty()) label("尚未獲得內功", 18, x, y + 80, muted);
        else
        {
            const UiRect list{x, y + 64, width, inspector_.h - 88};
            inspectorScroll_ = controls_->addChild<InspectorGrid>(*this, list, std::move(items));
        }
        return;
    }
    const auto& ng = neigongDefinition(session_.content(), page_.neigongId);
    label("內功詳情", 24, x, y + 8, gold);
    asset("chess-magic-icons", ng.iconId, {x, y + 64, 64, 64}, true);
    label(ng.name, 22, x + 78, y + 80, chessRewardTierColor(ng.tier), width - 82, 2);
    rows = panelTextRowsForEffectDescription(describeGameplayEffects(ng.effects, EffectDescriptionStyle::Full));
    rows.insert(rows.begin(), {.text = "對所有成員自動生效", .spacingAfter = 12});
    inspectorBody().setText({x, y + 152, width, inspector_.h - 180}, rows, 19);
}

void ChessPreparationScreen::footer(const std::optional<DeploymentHelp>& help)
{
    const int y = footer_.y;
    panel(footer_);
    constexpr int navigationWidth = 88;
    const auto slot = [x = footer_.x + 96, y](int index)
    {
        return UiRect{ x + index * (navigationWidth + 10), y + 4, navigationWidth, 44 };
    };
    const bool cleared = chessExpeditionProgress(session_.state(), session_.content()).allComplete();
    const bool earlySummary = cleared && !observation_.campaignComplete;
    const bool challengeBlocked = help && !earlySummary;
    auto& expedition = button("expedition", slot(0), "遠征", challengeBlocked ? help->preview(slot(0))
        : menu(earlySummary ? &Controller::openExpeditionSummary : &Controller::chooseChallenge),
        {.tooltip = earlySummary ? "遠征戰績與再戰" : "遠征挑戰", .color = challengeBlocked ? muted : ink,
            .icon = earlySummary ? Icon::Victory : Icon::Expedition, .iconSize = 24});
    if (challengeBlocked) expedition.infoCard = help->card;
    button("equipment", slot(1), "包", openPage(View::Equipment),
        { .tooltip = "裝備行囊", .icon = Icon::Bag, .iconSize = 24 });
    button("overview", slot(2), "鑑", menu(&Controller::showOverviewMenu),
        { .tooltip = "圖鑑 · 羈絆、棋子、內功與效果", .icon = Icon::Catalog, .iconSize = 24 });
    auto& offline = button("offline", slot(3), "演", help ? help->preview(slot(3)) : menu(&Controller::showOfflineBattle),
        {.tooltip = "離線對戰", .color = help ? muted : ink, .icon = Icon::Duel, .iconSize = 24});
    if (help) offline.infoCard = help->card;
    const int cost = observation_.enemyRerollCost;
    button("reroll-enemy", slot(4), "改", menu(&Controller::showEnemyReroll),
        {.tooltip = observation_.campaignComplete
            ? "逆天改命 · 主線已通關，無下場主線敵軍可重抽"
            : std::format("逆天改命 · {} 金重抽下場主線敵軍，地圖可能不變", cost),
            .enabled = !observation_.campaignComplete,
            .color = observation_.campaignComplete ? muted : cost > observation_.money ? negative : ink,
            .icon = Icon::Dice, .iconSize = 24,
            .blockedReason = observation_.campaignComplete ? std::string{} : chessGoldShortfall(cost, observation_.money)});
    button("save", slot(5), "存", menu(&Controller::saveProgress),
        { .tooltip = "存檔", .icon = Icon::Save, .iconSize = 24 });
    button("load", slot(6), "讀", menu(&Controller::loadProgress),
        { .tooltip = "讀檔", .icon = Icon::Load, .iconSize = 24 });
    const UiRect primary{ bounds().w - 304, y + 4, 176, 44 };
    if (cleared && observation_.campaignComplete)
    {
        button("battle", primary, "遠征戰績", menu(&Controller::openExpeditionSummary),
            { .tooltip = "查看遠征戰績與目前陣容", .treatment = Treatment::Primary, .icon = Icon::Victory, .iconSize = 24 });
        return;
    }
    if (help)
    {
        const auto caption = observation_.deploymentOverflow ? std::format("超出 {} 人", observation_.deploymentOverflow) : help->card.title;
        button("battle", primary, caption, help->preview(primary),
            {.treatment = Treatment::Warning, .icon = Icon::Help, .iconSize = 22}).infoCard = help->card;
        return;
    }
    button("battle", primary, observation_.campaignComplete ? "已通關 · 遠征" : "進入戰鬥",
        menu(observation_.campaignComplete ? &Controller::chooseChallenge : &Controller::enterBattle),
        {.tooltip = "使用目前陣容出戰", .treatment = Treatment::Primary});
}

bool ChessPreparationScreen::guideAllows(const std::string& key) const
{
    if (key.starts_with("guide-")) return true;
    switch (guideStep_)
    {
    case 0: return key.starts_with("buy:") || key.starts_with("offer:");
    case 1: return key.starts_with("piece:") || key == "single-click"
        || key == "back" || key == "bench-prev" || key == "bench-next";
    case 2: return key == "refresh" || key == "lock";
    case 3: return key == "level" || key == "economy" || key == "experience" || key == "back";
    default: return false;
    }
}

void ChessPreparationScreen::guide()
{
    constexpr int totalSteps = 5;
    const auto& cfg = session_.content().balance();
    const UiRect headerRect{ 16, 10, bounds().w - 32, 52 };
    const bool step3InspectorOpen = guideStep_ == 3
        && (page_.view == View::Level || page_.view == View::Economy);
    auto recording = UIRenderer::getInstance()->record(guide_->content);
    const UiRect spotlight = guideStep_ == 1 ? UiRect{ team_.x, team_.y, team_.w, bench_.y + bench_.h - team_.y }
        : guideStep_ == 3 ? headerRect
        : guideStep_ == 4 ? footer_
        : shop_;
    const UiRect popup = guideStep_ == 1 ? shop_
        : guideStep_ == 3 ? UiRect{ team_.x + (team_.w - 800) / 2, 140, 800, 276 }
        : UiRect{ (bounds().w - 800) / 2, 148, 800, 256 };
    {
        // Cut out the live region(s) being explained and dim the rest of the screen with the shared backdrop.
        if (step3InspectorOpen)
        {
            fill({0, 0, bounds().w, headerRect.y}, canvasScrim);
            fill({0, headerRect.y, headerRect.x, headerRect.h}, canvasScrim);
            fill({headerRect.x + headerRect.w, headerRect.y, bounds().w - headerRect.x - headerRect.w, headerRect.h}, canvasScrim);
            fill({0, headerRect.y + headerRect.h, bounds().w, inspector_.y - (headerRect.y + headerRect.h)}, canvasScrim);
            fill({0, inspector_.y, inspector_.x, inspector_.h}, canvasScrim);
            fill({inspector_.x + inspector_.w, inspector_.y, bounds().w - inspector_.x - inspector_.w, inspector_.h}, canvasScrim);
            fill({0, inspector_.y + inspector_.h, bounds().w, bounds().h - inspector_.y - inspector_.h}, canvasScrim);
            for (const UiRect cutout : {headerRect, inspector_})
            {
                outline(cutout, context, Spacing::panelCorner);
                outline({cutout.x + 1, cutout.y + 1, cutout.w - 2, cutout.h - 2}, context, Spacing::panelCorner);
            }
        }
        else
        {
            fill({0, 0, bounds().w, spotlight.y}, canvasScrim);
            fill({0, spotlight.y, spotlight.x, spotlight.h}, canvasScrim);
            fill({spotlight.x + spotlight.w, spotlight.y, bounds().w - spotlight.x - spotlight.w, spotlight.h}, canvasScrim);
            fill({0, spotlight.y + spotlight.h, bounds().w, bounds().h - spotlight.y - spotlight.h}, canvasScrim);
            outline(spotlight, context, Spacing::panelCorner);
            outline({spotlight.x + 1, spotlight.y + 1, spotlight.w - 2, spotlight.h - 2}, context, Spacing::panelCorner);
        }
        popupSurface(popup);
    }
    const bool maxLevel = observation_.level >= cfg.maxLevel;
    const bool hasInterest = cfg.interestPercent > 0 && cfg.interestMax > 0 && !observation_.campaignComplete;
    const bool hasBans = observation_.maximumBanCount > 0 || cfg.banCountPerLevel > 0 || !cfg.banUnlocks.empty();
    std::string step3Body;
    if (maxLevel)
    {
        step3Body = "目前等級已滿，可查看各費商店機率";
    }
    else
    {
        const auto deployment = buildChessBuyExpDeploymentPreview(session_.state(), session_.content());
        const auto nextCapLevel = chessNextDeploymentCapLevel(session_.content(), observation_.level);
        if (deployment.next)
            step3Body = std::format("可花 {} 金買 {} 經驗；升至 {} 級多出戰 1 人並提高高費機率；主線勝利也會獲得經驗",
                cfg.buyExpCost, cfg.buyExpAmount, observation_.level + 2);
        else if (nextCapLevel)
            step3Body = std::format("可花 {} 金買 {} 經驗加快升級，提高高費機率（升至 {} 級多出戰 1 人）；主線勝利也會獲得經驗",
                cfg.buyExpCost, cfg.buyExpAmount, *nextCapLevel);
        else
            step3Body = std::format("可花 {} 金買 {} 經驗，提高高費棋子機率；主線勝利也會獲得經驗",
                cfg.buyExpCost, cfg.buyExpAmount);
    }
    if (hasInterest)
    {
        step3Body += std::format("\n點上方「金幣」可看主線存款利息（{}%，上限 {} 金）",
            cfg.interestPercent, cfg.interestMax);
        step3Body += hasBans ? "；結束導覽後點左上關卡看賽程圖，「禁」可封禁棋子或設定滿星續刷"
            : "；結束導覽後點左上關卡可開賽程圖，預覽敵軍與獎勵";
    }
    else
    {
        step3Body += hasBans ? "\n結束導覽後點左上關卡可開賽程圖預覽敵軍與獎勵，「禁」可封禁不要的棋子或設定滿星續刷"
            : "\n結束導覽後點左上關卡可開賽程圖，預覽各關敵軍與獎勵時程";
    }
    step3Body += step3InspectorOpen && page_.view == View::Level
        ? (maxLevel ? "\n右側顯示滿級商店機率，可直接按下一步繼續"
            : "\n右側即是升級面板：可看各費機率並點下方購買經驗，無須花費即可繼續")
        : "\n滑鼠點一下「等級」或觸控連點兩下可查看商店機率，無須花費即可繼續";

    const bool expeditionsCleared = chessExpeditionProgress(session_.state(), session_.content()).allComplete();
    const std::string step4Body = observation_.campaignComplete
        ? std::format("結束導覽後，下方「遠征」可挑戰各路強敵，「包」管裝備，「鑑」看圖鑑，「演」可離線切磋，「存／讀」存讀檔\n"
            "戰敗無懲罰，可調整站位與陣容重試；手機長按看說明。{}，右上「？」隨時重看導覽",
            expeditionsCleared ? "右側可查看「遠征戰績」" : "點右側「已通關 · 遠征」挑戰遠征")
        : "結束導覽後，下方「遠征」不推主線可拿首勝獎勵，「包」管裝備，「鑑」看圖鑑，「改」重抽主線敵軍，「存／讀」存讀檔\n"
          "戰敗無懲罰，可調整站位與陣容重試；手機長按看說明。點「進入戰鬥」開戰，右上「？」隨時重看導覽";

    const std::array<std::string, totalSteps> titles{
        "點商店的金幣購買",
        "在出戰與候補之間移動",
        "刷新與鎖定商店",
        maxLevel ? "等級、商店機率與頂列資訊" : "等級、購買經驗與頂列資訊",
        "準備好，就出戰",
    };
    const std::array<std::string, totalSteps> descriptions{
        "下方就是真正的商店：點肖像查看資料，點金幣價格或雙擊即可購買（平時也可拖曳頭像指定候補或出戰）\n"
        "三枚同角色同星自動合成；金框代表買後立刻升星，藍框代表已持有；這裡的操作會使用本局金幣",
        std::format("雙擊移動，點候補列箭頭可改為單擊。拖到出戰區優先上陣，滿員時拖到棋子上交換\n"
                    "僅出戰棋子計入羈絆與勝場成長，{}",
            cfg.starCostMult == 3 ? "出售 1–3 星原價退金，穿戴裝備自動退回行囊" : "出售棋子會歸還穿戴中的裝備"),
        "刷新圖示旁顯示花費，鎖頭亮起則下關保留商品\n"
        "手機再點一次確認刷新；三星角色預設不再出現，可在頂列「禁」選擇該角色繼續刷新，點書籤可收藏目標棋子",
        std::move(step3Body),
        std::move(step4Body),
    };
    label(titles[guideStep_], 24, popup.x + 24, popup.y + 18, gold);
    label(std::format("{} / {}", guideStep_ + 1, totalSteps), 18, popup.x + popup.w - 118, popup.y + 22, muted);
    const auto finish = [this] { finishGuide(); };
    button("guide-dismiss", {popup.x + popup.w - 52, popup.y + 10, 40, 40}, "", finish,
        {.tooltip = "關閉教學", .icon = Icon::Close}, guide_);
    const auto layout = layoutPanelText(paragraph(descriptions[guideStep_]), popup.w - 48, 20);
    for (const auto& row : layout.lines)
        label(row.text, row.fontSize, popup.x + 24 + row.indentPixels, popup.y + 56 + row.y, ink);
    const int bottom = popup.y + popup.h - 52;
    button("guide-close", {popup.x + 16, bottom, 104, 40}, "結束導覽", finish, {}, guide_);
    const auto advance = [this](int step) -> UiAction {
        return [this, step] {
            const int previous = guideStep_;
            guideStep_ += step;
            if (previous == 3 && (page_.view == View::Level || page_.view == View::Economy))
            {
                page_ = {};
                history_.clear();
            }
            if (guideStep_ == totalSteps) finishGuide();
            else rebuild();
        };
    };
    button("guide-prev", {popup.x + popup.w - 280, bottom, 112, 40}, "上一步", advance(-1), {.enabled = guideStep_ > 0}, guide_);
    button("guide-next", {popup.x + popup.w - 152, bottom, 128, 40}, guideStep_ == totalSteps - 1 ? "開始整備" : "下一步", advance(1),
        {.treatment = Treatment::Primary}, guide_);
    for (const auto& [key, control] : controlsByKey_)
    {
        const bool marked = guideStep_ == 0 ? key.starts_with("buy:")
            : guideStep_ == 1 ? key == "single-click"
            : guideStep_ == 2 ? key == "refresh" || key == "lock"
            : guideStep_ == 3 ? key == "level" || key == "economy"
                || (page_.view == View::Level && key == "experience")
            : false;
        if (marked) outline(control->bounds(), context, 4);
    }
}

void ChessPreparationScreen::finishGuide()
{
    guideStep_ = -1;
    clearPointerInteraction();
    auto settings = SystemSettings::getInstance()->snapshot();
    settings.preparationGuideSeen = true;
    SystemSettings::getInstance()->update(settings);
    rebuild("guide");
}

UiAction ChessPreparationScreen::levelAction(UiRect anchor)
{
    return [this, anchor](UiFlow ui) -> UiTask<> {
        confirmation_.reset();
        levelCard_->hide();
        if (touchInput_ && !hasKeyboardFocus())
        {
            ChessPreviewOverlay preview(anchor);
            preview.card->addChild<LevelCard>(*this)->show(anchor, &preview);
            if (!co_await ui.run(preview)) co_return;
        }
        co_await openPage(View::Level)(ui);
    };
}

UiAction ChessPreparationScreen::openPage(View view, int neigongId)
{
    return [this, view, neigongId] {
        if (page_.view != view) navigate({.view = view, .selection = page_.selection, .neigongId = neigongId});
    };
}

void ChessPreparationScreen::navigate(Page next)
{
    if (page_.view != next.view)
    {
        page_.focus = focusKey();
        history_.push_back(std::move(page_));
    }
    page_ = std::move(next);
    rebuild();
}

void ChessPreparationScreen::back()
{
    if (replacementIncomingId_ >= 0)
    {
        replacementIncomingId_ = -1;
        clicks_.reset();
    }
    else if (page_.view == View::Piece)
        page_.character = {};
    else
    {
        assert(!history_.empty());
        page_ = std::move(history_.back());
        history_.pop_back();
    }
    rebuild(std::exchange(page_.focus, {}));
}

void ChessPreparationScreen::inspect(ChessPreparationSelection selection)
{
    if (page_.view == View::Equipment && selection.instanceId >= 0)
    {
        const bool updateEffects = equipmentPopover_->touchDetails();
        page_.selection = selection;
        rebuild();
        if (updateEffects) showEquipmentDetails(page_.equipmentId);
        return;
    }
    page_ = {.selection = selection};
    history_.clear();
    rebuild();
}

UiAction ChessPreparationScreen::equip(int equipmentId, int targetInstanceId)
{
    const auto* item = equipmentInstance(session_.state(), equipmentId);
    const char* message = targetInstanceId < 0 ? "已卸回行囊"
        : item && item->assignedChessInstanceId >= 0 ? "已轉交"
        : "已裝備";
    return command({.type = ChessActionType::Equip, .targetChessInstanceId = targetInstanceId,
        .equipmentInstanceId = equipmentId}, message);
}

template<class T>
UiAction ChessPreparationScreen::menu(UiTask<T> (Controller::*open)(UiFlow&))
{
    return [this, open](UiFlow ui) -> UiTask<> {
        if constexpr (std::is_void_v<T>) co_await (controller_.*open)(ui);
        else if (co_await (controller_.*open)(ui))
        {
            complete(0);
            co_return;
        }
        rebuildAfterAction();
    };
}

UiAction ChessPreparationScreen::command(ChessAction action, std::string message)
{
    return [this, action = std::move(action), message = std::move(message)](UiFlow ui) {
        requestAction(ui, action, message);
    };
}

void ChessPreparationScreen::requestAction(UiFlow& ui, const ChessAction& action, const std::string& message)
{
    const auto result = controller_.submitGuiAction(ui, action);
    const auto* control = findControl(focusKey());
    std::string warning;
    if (!result.accepted && action.type == ChessActionType::SetDeployment)
        warning = movementWarning(result.error);
    if (!result.accepted && action.type == ChessActionType::BuyShopSlot)
    {
        const int role = observation_.shop[action.shopSlot].roleId;
        const int price = ChessManagementRules::pieceValue(session_.state(), session_.content(), role, 1);
        warning = purchaseWarning(result.error, price, observation_.money);
    }
    if (!result.accepted && warning.empty()) warning = result.description;
    showNotice(control ? control->bounds() : inspector_, result.accepted ? message : warning,
        result.accepted ? Notice::Success : Notice::Warning);
    if (result.accepted)
    {
        std::erase_if(luckFeedback_, [](const auto& feedback) { return Engine::getTicks() >= feedback.until; });
        arrivalIds_.clear();
        arrivalMerged_ = false;
        for (const auto& event : result.events)
        {
            if (event.type == ChessSemanticEventType::LuckGranted)
            {
                std::erase_if(luckFeedback_, [&](const auto& feedback) { return feedback.instanceId == event.primaryId; });
                luckFeedback_.push_back({event.primaryId, event.value, Engine::getTicks() + luckFeedbackDurationMs});
            }
            if (event.type == ChessSemanticEventType::LateBloomerEvolved)
                notice_ = std::format("{}突破四星！", session_.content().role(event.secondaryId)->Name);
            if (event.type == ChessSemanticEventType::ChessPurchased || event.type == ChessSemanticEventType::ChessMerged
                || event.type == ChessSemanticEventType::LateBloomerEvolved)
            {
                arrivalIds_.push_back(event.primaryId);
                if (event.type != ChessSemanticEventType::ChessPurchased) arrivalMerged_ = true;
            }
        }
        if (arrivalMerged_) playChessUpgradeSound();
        if (!arrivalIds_.empty()) arrivalUntil_ = Engine::getTicks() + 1200;
    }
    if (result.accepted && action.type == ChessActionType::RefreshShop && page_.selection.shopSlot >= 0)
        page_.selection = {};

    const bool animate = result.accepted && (action.type == ChessActionType::SetDeployment
        || action.type == ChessActionType::SetFormation || action.type == ChessActionType::SellChess
        || action.type == ChessActionType::BuyShopSlot);
    auto origins = animate ? cardFrames() : std::map<int, UiRect>{};
    if (result.accepted && action.type == ChessActionType::BuyShopSlot)
    {
        const auto destination = chessPreparationPurchaseDestination(session_.state(), result);
        assert(destination);
        const auto& piece = session_.state().roster.at(*destination);
        page_ = {.selection = {.instanceId = *destination}};
        history_.clear();
        notice_ = std::format("{} {} {} · {}", arrivalMerged_ ? "合成完成" : "已招募",
            session_.content().role(piece.roleId)->Name, chessStars(piece.star), piece.deployed ? "出戰" : "候補");
        const auto& bench = rosterOrder_.bench;
        if (!piece.deployed) benchPages_.reveal(int(std::ranges::find(bench, *destination) - bench.begin()));
        if (!arrivalMerged_)
        {
            const auto* offer = findControl(std::format("offer:{}:{}", action.shopSlot, piece.roleId));
            assert(offer);
            origins.emplace(*destination, offer->bounds());
        }
    }
    std::string focus;
    if (result.accepted && action.type == ChessActionType::Equip && action.targetChessInstanceId < 0)
    {
        if (page_.view == View::Equipment)
            focus = page_.selection.instanceId >= 0 ? "equip" : "inspector-scroll";
        else if (const auto* piece = rosterPiece(session_.state(), page_.selection.instanceId))
            focus = std::format("character:{}:equip", piece->roleId);
    }
    rebuildAfterAction(std::move(focus));
    if (animate) animateCardsFrom(origins);
}

void ChessPreparationScreen::rebuildAfterAction(std::string focus)
{
    // Submenus can change capacity through equipment or a deferred talent choice.
    const int previousBonus = observation_.deploymentBonus;
    const auto previousSources = std::move(observation_.deploymentBonusSources);
    rebuild(std::move(focus));
    if (previousBonus != observation_.deploymentBonus)
    {
        const bool gained = observation_.deploymentBonus > previousBonus;
        const auto& sources = gained ? observation_.deploymentBonusSources : previousSources;
        const int change = std::abs(observation_.deploymentBonus - previousBonus);
        showNotice(findControl("deployment-info")->bounds(),
            std::format("{} · 出戰上限 {}{}", sources.front(), gained ? "+" : "-", change), gained ? Notice::Gain : Notice::Warning);
    }
}

void ChessPreparationScreen::buy(UiFlow& ui, int slot, ChessPurchaseDestination destination)
{
    requestAction(ui, {.type = ChessActionType::BuyShopSlot, .shopSlot = slot, .purchaseDestination = destination}, {});
}

void ChessPreparationScreen::movePiece(UiFlow& ui, int id, int swapId)
{
    page_.selection = {.instanceId = id};
    page_.character = {};
    requestAction(ui, chessPreparationDeployment(session_.state(), id, swapId),
        swapId >= 0 ? "已替換出戰" : session_.state().roster.at(id).deployed ? "棋子已撤回候補" : "棋子已上陣");
}

void ChessPreparationScreen::draw()
{
    UIRenderer::getInstance()->draw(content_);
}

void ChessPreparationScreen::layout()
{
    const auto& pointer = PointerInput::instance();
    if (openedFrom_ && (!pointer.hasMouseHover() || !openedFrom_->contains(pointer.logicalPointerUiPosition())))
        openedFrom_.reset();
    if (inspectorScroll_) page_.scrollY = inspectorScroll_->offset().y;
    // Reading or scrolling the effects breaks the pair of taps on an inventory tile.
    if (equipmentPopover_->touchDetails() && focusedChild() == equipmentPopover_) clicks_.reset();
    const auto now = Engine::getTicks();
    const bool moving = std::ranges::any_of(cardMotions_, [&](const auto& entry) { return entry.second.active(now); });
    for (const auto& [key, control] : controlsByKey_)
        if (key.starts_with("piece:") || key.starts_with("piece-gear:")) control->setVisible(!moving);
}

Widget::PointerResult ChessPreparationScreen::Control::onPointerEvent(const PointerEvent& event)
{
    using enum PointerPhase;
    using enum PointerResult;
    if (event.phase == Cancel)
    {
        screen.clearPointerInteraction();
        return Handled;
    }
    screen.touchInput_ = event.source == PointerSource::Touch || GameUtil::isMobileDevice();
    if (event.phase == ButtonDown && screen.equipmentPopover_->touchDetails()
        && !screen.inspector_.contains(event.uiPosition) && !screen.bench_.contains(event.uiPosition)
        && !key.starts_with("piece:") && !key.starts_with("piece-gear:"))
    {
        screen.dismissEquipmentPopover();
        return Handled;
    }
    if (avatarSource && (screen.guideStep_ < 0 || screen.guideStep_ == 1) && screen.replacementIncomingId_ < 0)
    {
        const auto result = screen.dragAvatar(event, *avatarSource);
        if (result != Ignored) return result;
    }

    auto& preview = screen.previewPress_;
    auto& clicks = screen.clicks_;
    const bool inside = inSideUi(event.uiPosition);
    if (event.phase == Motion)
    {
        if (hasPointerCapture() && !inside) preview.move({});
        return Ignored;
    }
    if (event.button != SDL_BUTTON_LEFT) return Ignored;
    if (event.phase == ButtonDown)
    {
        if (!shortcut) clicks.reset();
        if (screen.touchInput_ && hasPreview() && touchOpenLabel.empty())
        {
            preview.start(key, Engine::getTicks());
            bindPreview();
        }
        return Ignored;
    }
    if (event.phase != ButtonUp) return Ignored;
    if (preview.release(Engine::getTicks()))
    {
        clicks.reset();
        screen.dismissEquipmentPopover();
        return Handled;
    }
    if (!inside || !shortcut)
    {
        clicks.reset();
        return Ignored;
    }
    const bool piece = avatarSource && avatarSource->kind != AvatarSource::Kind::Shop;
    const auto& identity = piece && avatarSource->kind == AvatarSource::Kind::Lineup ? key + ":deployed" : key;
    if (!clicks.release(identity, event.clicks, event.timestamp, screen.touchInput_, piece && screen.singleClickMovement_))
        return Ignored;
    screen.confirmation_.reset();
    activate(shortcut);
    return Handled;
}

Widget::PointerResult ChessPreparationScreen::dragAvatar(const PointerEvent& event, AvatarSource source)
{
    if (event.phase == PointerPhase::ButtonDown && event.button == SDL_BUTTON_LEFT)
    {
        avatarDrag_ = AvatarDrag{source, event.uiPosition, event.uiPosition};
        return PointerResult::Ignored;
    }
    if (!avatarDrag_ || (event.phase != PointerPhase::Motion && event.phase != PointerPhase::ButtonUp))
        return PointerResult::Ignored;

    auto& drag = *avatarDrag_;
    drag.position = event.uiPosition;
    drag.insidePresent = event.insidePresent;
    if (!drag.active)
    {
        if (previewPress_.visible(Engine::getTicks()))
        {
            avatarDrag_.reset();
            return PointerResult::Ignored;
        }
        if (drag.position.distanceTo(drag.start) < 8)
        {
            if (event.phase == PointerPhase::ButtonUp) avatarDrag_.reset();
            return PointerResult::Ignored;
        }
        previewPress_.reset();
        clicks_.reset();
        confirmation_.reset();
        clearPreview();
        drag.active = true;
        // A benched piece can unlock its own slot even when every visible card is occupied.
        drag.canEnlist = source.kind == AvatarSource::Kind::Bench
            && session_.validateAction(chessPreparationDeployment(session_.state(), source.id)) == ChessRuleErrorCode::None;
        if (drag.canEnlist && observation_.deployedCount == observation_.maximumDeployment)
            drag.bonusSlot = findControl("all-combos")->bounds();
    }

    if (event.phase == PointerPhase::ButtonUp)
    {
        const auto drop = avatarDropAt(drag);
        avatarDrag_.reset();
        if (drop)
        {
            activate([this, source, drop = *drop](UiFlow ui)
                {
                    dropAvatar(ui, source, drop);
                });
        }
    }
    return PointerResult::Handled;
}

std::optional<ChessPreparationScreen::AvatarDrop> ChessPreparationScreen::avatarDropAt(const AvatarDrag& drag) const
{
    if (!drag.insidePresent) return std::nullopt;
    if (drag.bonusSlot && drag.bonusSlot->contains(drag.position))
        return AvatarDrop{AvatarDrop::Kind::Lineup, *drag.bonusSlot};

    if (drag.source.kind == AvatarSource::Kind::Lineup)
    {
        const auto slot = std::ranges::find_if(lineupSlots_, [&](UiRect frame) { return frame.contains(drag.position); });
        if (slot != lineupSlots_.end())
        {
            const int index = static_cast<int>(slot - lineupSlots_.begin());
            const auto& deployed = rosterOrder_.deployed;
            if (deployed[std::min(index, static_cast<int>(deployed.size()) - 1)] != drag.source.id)
                return AvatarDrop{AvatarDrop::Kind::Reorder, *slot, index};
        }
    }
    const auto* source = drag.source.kind == AvatarSource::Kind::Shop ? nullptr : &session_.state().roster.at(drag.source.id);
    return chessPreparationTransferAt(source, drag.canEnlist, drag.position, lineupDropArea_, benchDropArea_, pieceCards_);
}

void ChessPreparationScreen::dropAvatar(UiFlow& ui, AvatarSource source, const AvatarDrop& drop)
{
    if (source.kind == AvatarSource::Kind::Shop)
    {
        buy(ui, source.id, drop.kind == AvatarDrop::Kind::Bench
            ? ChessPurchaseDestination::Bench : ChessPurchaseDestination::Lineup);
        return;
    }
    if (drop.kind != AvatarDrop::Kind::Reorder)
    {
        movePiece(ui, source.id, drop.kind == AvatarDrop::Kind::Swap ? drop.target : -1);
        return;
    }
    if (auto action = rosterOrder_.reorder(session_.state(), source.id, drop.target))
        requestAction(ui, std::move(*action), "出戰順序已更新");
}

void ChessPreparationScreen::drawAvatarDrag()
{
    const auto& drag = *avatarDrag_;
    constexpr int size = 60;
    const UiRect frame{
        std::clamp(static_cast<int>(drag.position.x) - size / 2, 0, bounds().w - size),
        std::clamp(static_cast<int>(drag.position.y) - size / 2, 0, bounds().h - size), size, size };
    if (drag.bonusSlot)
    {
        popupSurface(*drag.bonusSlot);
        controlLabel(*drag.bonusSlot, "上陣 +1", 20, positive, Icon::Up, positive);
        outline(*drag.bonusSlot, positive, Spacing::controlCorner);
    }
    if (const auto drop = avatarDropAt(drag))
    {
        if (drop->kind == AvatarDrop::Kind::Swap)
        {
            attentionOutline(drop->frame, context);
            const auto& piece = session_.state().roster.at(drop->target);
            const auto caption = std::format("交換 · {}", session_.content().role(piece.roleId)->Name);
            auto hint = UiGeometry::placeNear(frame, {Font::getTextDrawSize(caption) * 9 + 24, 34},
                UiGeometry::inset(bounds(), Spacing::gutter), UiGeometry::Side::Above, UiGeometry::Alignment::Center);
            popupSurface(hint);
            label(caption, 18, hint.x + 12, hint.y + 8, context);
        }
        else outline(drop->frame, focusLine, Spacing::controlCorner);
    }
    popupSurface(frame);
    asset("head", drag.source.headId, UiGeometry::inset(frame, 4), true);
}

ChessInfoCardContent ChessPreparationScreen::Control::touchContent() const
{
    if (!tooltipRows.empty()) return {.rows = tooltipRows};
    return ChessPanelControl::touchContent();
}

void ChessPreparationScreen::Control::bindPreview()
{
    using namespace std::chrono_literals;
    const auto delay = screen.touchInput_ && !screen.hasKeyboardFocus() ? UiLongPress::delay : equipmentId >= 0 ? 140ms : 260ms;
    onHover([this] { screen.previewControl(*this); }, delay);
}

ChessPreparationScreen::Control* ChessPreparationScreen::findControl(std::string_view key) const
{
    const auto it = controlsByKey_.find(key);
    return it == controlsByKey_.end() ? nullptr : it->second;
}

std::string ChessPreparationScreen::focusKey()
{
    auto* group = focusedChild() == guide_ ? guide_ : controls_;
    auto* focused = group->focusedChild();
    if (focused && focused == inspectorScroll_) return "inspector-scroll";
    return focused ? static_cast<Control*>(focused)->key : std::string{ };
}

Widget::PointerResult ChessPreparationScreen::onPointerEvent(const PointerEvent& event)
{
    if (event.phase == PointerPhase::Cancel)
    {
        clearPointerInteraction();
        return PointerResult::Handled;
    }
    if (event.phase == PointerPhase::ButtonDown)
    {
        confirmation_.reset();
        clicks_.reset();
        if (equipmentPopover_->touchDetails() && !equipmentPopover_->inSideUi(event.uiPosition)
            && !inspector_.contains(event.uiPosition))
        {
            dismissEquipmentPopover();
            return PointerResult::Handled;
        }
    }
    touchInput_ = event.source == PointerSource::Touch || GameUtil::isMobileDevice();
    if (event.phase == PointerPhase::Wheel && event.wheel.y)
    {
        if (inspector_.contains(event.uiPosition) && inspectorScroll_ && inspectorScroll_->available()
            && !popoverShield_->getVisible() && inspectorScroll_->wheel(event.wheel)) return PointerResult::Handled;
        if (turnPage(event.uiPosition, event.wheel.y > 0 ? -1 : 1)) return PointerResult::Handled;
    }
    return PointerResult::Ignored;
}

bool ChessPreparationScreen::turnPage(UiPoint at, int step)
{
    if (guideStep_ >= 0 || replacementIncomingId_ >= 0 || popoverShield_->getVisible()) return false;
    const auto arrow = [&](const std::string& key) { return findControl(chessPageKey(key, step)); };
    auto* control = bench_.contains(at) ? arrow("bench") : shop_.contains(at) ? arrow("shop") : nullptr;
    return control && control->available() && control->activate();
}

void ChessPreparationScreen::clearPointerInteraction()
{
    levelCard_->hide();
    tooltip_.reset();
    avatarDrag_.reset();
    previewPress_.reset();
    clicks_.reset();
    confirmation_.reset();
}

bool ChessPreparationScreen::onNavigate(UiNavigation navigation)
{
    if (navigation.repeated) return true;
    if (!navigation.isScrollKey() || popoverShield_->getVisible()) return false;
    const auto* focused = controls_->focusedChild();
    if (navigation.isPage() && focused && turnPage(focused->bounds().center(), navigation.step())) return true;
    return inspectorScroll_ && inspectorScroll_->available() && inspectorScroll_->routeScrollKey(navigation);
}

void ChessPreparationScreen::dismiss()
{
    // Passive hints must never consume Back or leave a destructive action armed.
    if (!confirmation_.armedKey.empty())
    {
        confirmation_.reset();
        rebuild();
    }
    else if (levelCard_->getVisible())
        clearPreview();
    else if (equipmentPopover_->getVisible())
    {
        dismissEquipmentPopover();
    }
    else if (replacementIncomingId_ >= 0)
    {
        back();
    }
    else if (guideStep_ >= 0)
        finishGuide();
    else if (page_.view == View::Piece && !page_.character.expanded())
        complete(0);
    else
        back();
}

void ChessPreparationScreen::showEquipmentDetails(int equipmentId, bool pin)
{
    tooltip_.reset();
    const bool touch = touchInput_ && !hasKeyboardFocus();
    equipmentPopover_->show(equipmentId, inspector_, touch ? EquipmentPopover::Touch : EquipmentPopover::Detailed);
    if (touch || !pin) return;
    popoverShield_->setVisible(true);
    equipmentPopover_->body->focus();
}

void ChessPreparationScreen::dismissEquipmentPopover()
{
    clicks_.reset();
    tooltip_.reset();
    dismissedPopoverId_ = equipmentPopover_->getVisible() ? equipmentPopover_->equipmentId : -1;
    equipmentPopover_->hide();
    popoverShield_->setVisible(false);
    controls_->focus();
}

void ChessPreparationScreen::clearPreview()
{
    levelCard_->hide();
    tooltip_.reset();
    if (popoverShield_->getVisible())
    {
        return;
    }
    equipmentPopover_->hide();
    dismissedPopoverId_ = -1;
}

void ChessPreparationScreen::showNotice(UiRect anchor, std::string message, Notice kind)
{
    tooltip_.reset();
    notice_ = std::move(message);
    noticeAnchor_ = anchor;
    noticeColor_ = kind == Notice::Warning ? negative : kind == Notice::Gain ? positive : gold;
    noticeUntil_ = Engine::getTicks() + (kind == Notice::Warning ? 4000 : 2080);
}

void ChessPreparationScreen::drawActionFeedback()
{
    const auto* armed = confirmation_.armedKey.empty() ? nullptr : findControl(confirmation_.armedKey);
    const bool confirming = armed && armed->options.touchConfirmation;
    if (!confirming && (notice_.empty() || Engine::getTicks() >= noticeUntil_)) return;
    const auto anchor = confirming ? armed->bounds() : noticeAnchor_;
    const auto& message = confirming ? "再點一次確認" : notice_;
    const int width = std::min(360, Font::getTextDrawSize(message) * 8 + 24);
    const auto rows = wrapDisplayText(message, (width - 24) / 8, true);
    const int height = static_cast<int>(rows.size()) * 20 + 16;
    const auto frame = UiGeometry::placeNear(anchor, { width, height }, { 16, 80, bounds().w - 32, bounds().h - 88 },
        UiGeometry::Side::Above, UiGeometry::Alignment::Center);
    // Place feedback next to the source action; success toasts fade quickly while touch two-tap confirmations stay until resolved.
    const double opacity = confirming ? 1.0 : std::clamp((noticeUntil_ - Engine::getTicks()) / 360.0, 0.0, 1.0);
    if (confirming) popupSurface(frame);
    else fill(frame, { detailFill.r, detailFill.g, detailFill.b, static_cast<uint8_t>(246 * opacity) }, 5);
    auto color = confirming ? gold : noticeColor_;
    color.a = static_cast<uint8_t>(255 * opacity);
    for (int i = 0; i < static_cast<int>(rows.size()); ++i)
        Font::getInstance()->draw(rows[i], 16, frame.x + 12, frame.y + 8 + i * 20, color);
}

void ChessPreparationScreen::showTooltip(const Control& control)
{
    if (control.infoCard)
    {
        tooltip_ = Tooltip{ .frame = control.bounds(), .card = control.infoCard };
        return;
    }
    auto rows = control.tooltipRows;
    if (rows.empty()) rows.push_back({.text = control.tooltip});
    else if (!control.tooltip.empty()) rows.push_back({.text = control.tooltip, .tone = PanelTextTone::Inactive});
    int textWidth = 0;
    for (auto& row : rows)
    {
        textWidth = std::max(textWidth, Font::getTextDrawSize(row.text) * 8);
        if (row.terms.empty() && row.glossary.text.empty()) row.terms = chessEffectTerms(row.text);
    }
    const int width = std::clamp(textWidth + 24, 80, std::min(480, bounds().w - 40));
    auto layout = layoutPanelText(rows, width - 24, 16, true);
    const int height = layout.height + 20;
    const auto frame = UiGeometry::placeNear(control.bounds(), { width, height }, { 20, 8, bounds().w - 40, bounds().h - 16 },
        control.tooltipBelow ? UiGeometry::Side::Below : UiGeometry::Side::Above);
    tooltip_ = Tooltip{ frame, std::move(layout) };
}

void ChessPreparationScreen::previewControl(const Control& control)
{
    if (openedFrom_ == control.bounds() && !hasKeyboardFocus()) return;
    const bool touch = touchInput_ && !hasKeyboardFocus();
    if (guideStep_ >= 0 || replacementIncomingId_ >= 0 || popoverShield_->getVisible() || (avatarDrag_ && avatarDrag_->active)
        || (touch && (!previewPress_.active() || previewPress_.key != control.key))) return;

    if (control.equipmentId >= 0)
        return previewEquipment(control.equipmentId, control.key.starts_with("piece-gear:") ? control.bounds() : inspector_);
    clearPreview();
    if (control.previewsLevel) return levelCard_->show(control.bounds());
    if (control.hasPreview()) showTooltip(control);
}

void ChessPreparationScreen::previewEquipment(int id, UiRect anchor)
{
    if (popoverShield_->getVisible() || id == dismissedPopoverId_) return;
    levelCard_->hide();
    tooltip_.reset();
    dismissedPopoverId_ = -1;
    if (id != equipmentPopover_->equipmentId || !equipmentPopover_->getVisible()) equipmentPopover_->show(id, anchor);
}

void ChessPreparationScreen::drawTopmostOverlay()
{
    drawActionFeedback();
    if (avatarDrag_ && avatarDrag_->active) return drawAvatarDrag();
    if (guideStep_ >= 0) return;
    if (drawHoverPreview() || !tooltip_) return;
    const auto &[frame, layout, card] = *tooltip_;
    if (card) return drawChessInfoPreview(*card, frame);
    popupSurface(frame);
    drawChessTermLines(layout.lines, frame.x + 12, frame.y + 10);
}

UiTask<void> ChessPreparationScreen::train(UiFlow ui, int instanceId)
{
    const auto &piece = session_.state().roster.at(instanceId);
    const auto name = session_.content().role(piece.roleId)->Name;
    if (co_await confirmChessAction(ui, {.title = std::format("確認培養「{}」", name), .accept = "確定培養",
        .description = chessLateBloomerSelectionDescription(session_.content(), piece)}))
    {
        requestAction(ui, {.type = ChessActionType::ChooseLateBloomer, .chessInstanceId = instanceId}, std::format("已選定{}，出戰勝場會累積培養進度", name));
    }
}

} // namespace KysChess
