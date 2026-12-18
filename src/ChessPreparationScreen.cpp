#include "ChessPreparationScreen.h"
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
#include "ChessTalentUi.h"
#include "ChessUiStyle.h"
#include "GameUtil.h"
#include "Save.h"
#include "SystemSettings.h"
#include "TextureManager.h"
#include "UiGeometry.h"
#include "UiScrollArea.h"

#include <cmath>
#include <array>
#include <format>
#include <limits>
#include <utility>

namespace KysChess
{
namespace
{
using namespace ChessUiStyle;
constexpr Color equipmentContext = context;
constexpr int luckFeedbackDurationMs = 1440;

// Engine UI is fixed at 1280x720; the shared presentation layer scales canvas and touch coordinates.
void fill(UiRect frame, Color color, int radius = 0)
{
    UIRenderer::getInstance()->fillRoundedRect(color, frame.x, frame.y, frame.w, frame.h, radius);
}

void outline(UiRect frame, Color color, int radius)
{
    UIRenderer::getInstance()->drawRoundedRect(color, frame.x, frame.y, frame.w, frame.h, radius);
}

std::vector<PanelTextSourceRow> paragraph(const std::string& value)
{
    std::vector<PanelTextSourceRow> rows;
    for (const auto& part : wrapLines(value, 200))
        if (!part.empty()) rows.push_back({.text = part, .spacingAfter = 4});
    return rows;
}

struct EquipmentGlossaryTerm : UiRegion
{
    using Key = std::pair<int, int>;
    explicit EquipmentGlossaryTerm(Key position) : key(position) {}
    Key key;
};
}

struct ChessPreparationScreen::EquipmentPopover : UiFocusGroup
{
    explicit EquipmentPopover(ChessPreparationScreen& screen)
        : screen(screen), body(addChild<UiScrollArea>()), termControls(*body)
    {
        close = addChild<UiRegion>();
        setVisible(false);
    }

    void show(int id, bool pinned = false)
    {
        if (!getVisible() || equipmentId != id)
        {
            body->scrollBy({ -body->offset().x, -body->offset().y });
        }
        equipmentId = id;
        const auto* equipment = equipmentInstance(screen.session_.state(), id);
        assert(equipment);
        const auto metadata = chessEquipmentMetadata(screen.session_.content(), equipment->itemId);
        const auto* wearer = rosterPiece(screen.session_.state(), equipment->assignedChessInstanceId);
        const auto* recipient = screen.page_.view == View::Equipment ? rosterPiece(screen.session_.state(), screen.page_.selection.instanceId) : wearer;
        title = metadata.name;
        tier = chessRewardTierColor(metadata.tier);
        const std::string owner = wearer ? screen.session_.content().role(wearer->roleId)->Name : "行囊";
        context = recipient && recipient != wearer ? owner + " → " + screen.session_.content().role(recipient->roleId)->Name : wearer ? owner + " · 已裝備" :
                                                                                                                                        "未裝備";
        constexpr int width = 500;
        text = layoutPanelText(panelTextRowsForEquipment(screen.session_.content(), metadata,
                recipient ? std::optional{recipient->roleId} : std::nullopt, screen.session_.state().backboneConvertedRoleId),
            width - 60, 17, pinned);
        const int height = std::min(screen.bounds().h - 144, std::max(200, text.height + 154));
        const auto frame = UiGeometry::placeNear(screen.inspector_, { width, height },
            { 16, 80, screen.bounds().w - 32, screen.bounds().h - 152 },
            UiGeometry::Side::Left, UiGeometry::Alignment::Center);
        const int x = frame.x, y = frame.y;
        setFrame(frame);
        body->layout({ x + 20, y + 84, width - 60, height - 154 }, { width - 60, text.height });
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

    void layout() override
    {
        termControls.beginLayout();
        targets.clear();
        textDrawing = {};
        auto recording = UIRenderer::getInstance()->record(textDrawing);
        // Only a pinned popover lays out glossary links.
        for (const auto& mark : drawChessTermLines(text.lines, *body))
        {
            const auto clipped = UiGeometry::intersection(mark.frame, body->viewport());
            if (!clipped) continue;
            auto& control = termControls.place({mark.sourceRow, mark.sourceOffset}, *clipped,
                chessGlossaryAction(*clipped, mark.topic), true);
            control.deferTapToParent();
            targets.push_back({mark.topic, &control});
        }
        termControls.endLayout();
    }

    void draw() override
    {
        const auto frame = bounds();
        fill({ frame.x - 4, frame.y + 4, frame.w + 8, frame.h + 4 }, { 0, 0, 0, 65 }, 10);
        popupSurface(frame);
        fill({ frame.x + 20, frame.y + 20, 3, 28 }, tier);
        Font::getInstance()->draw(title, 22, frame.x + 36, frame.y + 24, tier);
        Font::getInstance()->draw(context, 15, frame.x + 36, frame.y + 54, muted);
        controlSurface(close->bounds(), close->interaction());
        const auto button = close->bounds();
        screen.icon(Icon::Close, { button.x + 12, button.y + 12, 20, 20 }, muted);
        UIRenderer::getInstance()->draw(textDrawing);
        Font::getInstance()->draw(body->maximum().y > 0 ? "滾輪／拖曳／Page Up、Down 捲動" : screen.popoverShield_->getVisible() ? "已固定 · 點外側或按 Esc 關閉" :
                                                                                                                                              "點選裝備可固定說明",
            14, frame.x + 20, frame.y + frame.h - 30, muted);
    }

    bool onNavigate(UiNavigation navigation) override
    {
        if (navigation.action == UiNavigation::Next || navigation.action == UiNavigation::Previous)
        {
            return false;
        }
        body->scroll(navigation);
        return true;
    }

    ChessPreparationScreen& screen;
    UiScrollArea* body;
    UiKeyedControls<EquipmentGlossaryTerm> termControls;
    UiRegion* close{ };
    std::vector<ChessTermTarget> targets;
    UIRenderer::Drawing textDrawing;
    int equipmentId{ };
    std::string title;
    std::string context;
    Color tier{ };
    PanelTextLayout text;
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

ChessPreparationScreen::ChessPreparationScreen(const ChessGameSession &session, ChessGuiSessionAdapter &controller)
    : session_(session), controller_(controller)
{
    controls_ = addChild<UiFocusGroup>();
    addChild<Cards>(*this);
    guide_ = addChild<Guide>();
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
    onHover([this] { clearPreview(); }, std::chrono::milliseconds(192));
    onBack([this] { dismiss(); });
    onOpen([this]
        {
            clearPointerInteraction();
            rosterOrder_.reconcile(session_.state());
            touchInput_ = GameUtil::isMobileDevice();
            singleClickMovement_ = SystemSettings::getInstance()->data().preparationSingleClick;
            guideStep_ = SystemSettings::getInstance()->data().preparationGuideSeen ? -1 : 0;
            rebuild();
        });
    onShortcut(SDLK_Q, [this] {
        if (replacementIncomingId_ >= 0) back();
        else if (guideStep_ >= 0) finishGuide();
        else complete(0);
    });
}

void ChessPreparationScreen::panel(UiRect frame)
{
    fill(frame, panelFill, Spacing::panelCorner);
}

void ChessPreparationScreen::text(std::string value, int x, int y, int size, Color color, int width, int lines)
{
    if (width <= 0)
    {
        Font::getInstance()->draw(value, size, x, y, color);
    }
    else
    {
        ChessUiStyle::label(value, size, x, y, color, width, lines);
    }
}

void ChessPreparationScreen::image(std::string group, int id, UiRect frame)
{
    ChessUiStyle::asset(group, id, frame, true);
}

void ChessPreparationScreen::icon(Icon symbol, UiRect frame, Color color)
{
    ChessUiStyle::asset("chess-preparation", iconId(symbol), frame, false, color);
}

ChessPreparationScreen::Control& ChessPreparationScreen::button(std::string key, UiRect frame, std::string label,
    UiAction action, ChessPreparationButtonOptions options)
{
    return button(*controls_, std::move(key), frame, std::move(label), std::move(action), std::move(options));
}

ChessPreparationScreen::Control& ChessPreparationScreen::button(UiFocusGroup& parent, std::string key, UiRect frame, std::string label,
    UiAction action, ChessPreparationButtonOptions options)
{
    if (replacementIncomingId_ >= 0 && key != "replace-cancel")
    {
        options.enabled = false;
    }
    auto& control = addControl(parent, std::move(key), frame, std::move(action), std::move(options));
    control.label = std::move(label);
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
        state.quiet = options.treatment == Treatment::Quiet;
        state.destructive = armed && !options.confirmationLabel.empty();
        const auto& caption = state.destructive ? options.confirmationLabel : *label;
        const auto frame = bounds();
        const int size = std::min(options.iconSize,
            caption.empty() ? frame.w : std::max(24, frame.w - 24 - Font::getTextDrawSize(caption) * 8));
        controlButton(frame, caption, 20, state, options.icon, options.color, size, options.color);
    }
    UIRenderer::getInstance()->draw(content);
    if (attention)
    {
        attentionOutline(bounds(), *attention, attentionThickness);
    }
}

void ChessPreparationScreen::onAccepted(const ChessAction& action)
{
    rosterOrder_.applyFormationOrder(action);
    rosterOrder_.reconcile(session_.state());
}

void ChessPreparationScreen::rebuild(std::string focus)
{
    if (focus.empty())
    {
        focus = focusKey();
    }
    controls_->clearChildren();
    glossaryTargets_.clear();
    guide_->clearChildren();
    guide_->setVisible(guideStep_ >= 0);
    content_ = { };
    guide_->content = { };
    controls_->focus();
    tooltip_.reset();
    equipmentPopover_->hide();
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
    footer_ = UiGeometry::takeBottom(main, 52 + (observation_.deploymentOverflow > 0 ? 24 : 0), gutter);
    inspector_ = UiGeometry::takeRight(main, std::max(300, bounds().w * 28 / 100), gutter);
    shop_ = UiGeometry::takeBottom(main, 172, gutter);
    bench_ = UiGeometry::takeBottom(main, 112, gutter);
    team_ = main;
    {
        auto recording = UIRenderer::getInstance()->record(content_);
        header();
        roster();
        shop();
        inspector();
        footer();
    }
    if (guideStep_ >= 0)
    {
        guide();
    }
    for (auto& control : controls()) control.bindPreview();
    layout();
    if (guideStep_ >= 0 && !guideAllows(focus))
    {
        focus = "guide-next";
    }
    if (auto* focused = findControl(focus); focused && focused->available())
    {
        focused->focus();
    }
    else
    {
        controls_->navigateFocus({ UiNavigation::Next });
    }
}

void ChessPreparationScreen::stageSummary(UiRect frame)
{
    auto& stage = button("difficulty", frame, {}, [this](UiFlow ui) -> UiTask<void>
        {
            co_await showChessProgressionScreen(ui, session_);
        });
    stage.tooltipBelow = true;
    auto& rows = stage.tooltipRows;
    const auto roadmap = buildChessProgressionRoadmap(session_.state(), session_.content());
    const auto difficulty = chessDifficultyDisplayName(observation_.difficulty);
    const Color difficultyColor = observation_.difficulty == Difficulty::Hard ? negative
        : observation_.difficulty == Difficulty::Easy ? positive : gold;

    auto recording = UIRenderer::getInstance()->record(stage.content);
    const int left = frame.x + 42;
    const int titleY = frame.y + (frame.h - Type::body) / 2 - 1;
    icon(Icon::Mountain, { frame.x + 8, frame.y + 8, 28, 28 });
    icon(Icon::Right, { frame.x + frame.w - 20, frame.y + 16, 12, 12 }, muted);
    text(difficulty, frame.x + frame.w - 32 - displayTextAdvance(difficulty, Type::body), titleY, Type::body, difficultyColor);
    if (roadmap.campaignComplete)
    {
        text("已通關", left, titleY, Type::body, positive);
        rows.push_back({ .text = "本局已通關 · 遠征模式開放", .spacingAfter = 4, .tone = PanelTextTone::Heading });
    }
    else
    {
        const auto& node = *roadmap.currentNode();
        const auto& act = *roadmap.currentAct();
        const auto number = std::to_string(node.fightNumber);
        text(number, left, titleY - 1, 20, ink);
        text(std::format(" / {} 關", roadmap.nodes.size()), left + displayTextAdvance(number, 20), titleY, Type::body, muted);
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
    rows.push_back({ .text = "點擊開啟完整賽程圖", .tone = PanelTextTone::Inactive });
}

void ChessPreparationScreen::header()
{
    panel({ 16, 10, bounds().w - 32, 52 });
    constexpr UiRect stageFrame{ 24, 14, 220, 44 };
    stageSummary(stageFrame);
    constexpr int gap = 12;
    constexpr UiRect economyFrame{ stageFrame.x + stageFrame.w + gap, 14, 112, 44 };
    const auto moneyText = std::to_string(observation_.money);
    auto& economy = button("economy", economyFrame, { }, openPage(View::Economy),
        { .tooltip = "查看金幣、利息與勝利收入" });
    {
        auto recording = UIRenderer::getInstance()->record(economy.content);
        icon(Icon::Coin, { economyFrame.x + 10, 22, 28, 28 });
        text(moneyText, economyFrame.x + 46, 25, 20, gold);
        icon(Icon::Right, { economyFrame.x + 94, 30, 12, 12 }, muted);
    }

    constexpr int levelX = economyFrame.x + economyFrame.w + gap;
    auto& level = button("level", { levelX, 14, 244, 44 }, { }, openPage(View::Level),
        { .tooltip = "查看經驗、修練與商店機率" });
    {
        auto recording = UIRenderer::getInstance()->record(level.content);
        icon(Icon::Cultivation, { levelX + 8, 23, 26, 26 });
        text(std::format("等級 {}", observation_.level + 1), levelX + 44, 25, 20, context);
        text(observation_.level < session_.content().balance().maxLevel ? std::format("經驗 {} / {}", observation_.experience, observation_.experienceForNextLevel) : "已滿級", levelX + 130, 28, 16, positive);
        icon(Icon::Right, { levelX + 230, 30, 12, 12 }, muted);
    }

    UiRect remaining{ 24, 14, bounds().w - 48, 44 };
    const auto systemFrame = UiGeometry::takeRight(remaining, 44, 6);
    const auto collapseFrame = UiGeometry::takeRight(remaining, 44, 6);
    const auto guideFrame = UiGeometry::takeRight(remaining, 44, 56);
    const auto bansFrame = UiGeometry::takeRight(remaining, 128, 16);
    const auto neigongsFrame = UiGeometry::takeRight(remaining, 80, 16);
    const auto talentFrame = UiGeometry::takeRight(remaining, 128);
    auto& talent = button("talent", talentFrame, observation_.talentName, openPage(View::Talent),
        { .tooltip = "查看天賦說明與效果", .icon = Icon::Spark, .iconSize = 28 });

    if (chessTalentNeedsAttention(session_.state(), session_.content()))
        talent.attention = chessShopRowOutlineStyle(ChessShopRowEmphasis::Owned).color;

    button("neigongs", neigongsFrame, std::to_string(observation_.obtainedNeigongIds.size()), openPage(View::Neigongs),
        { .tooltip = "已獲得內功與效果", .icon = Icon::Book, .iconSize = 28 });

    const int remainingBans = std::max(0, observation_.maximumBanCount - static_cast<int>(observation_.bans.size()));
    button("bans", bansFrame, std::format("禁({})", remainingBans), menu(&Controller::showBanManagement),
        { .tooltip = "管理已見角色的永久封禁；括號內為剩餘名額", .icon = Icon::Ban, .iconSize = 28 });

    button("guide", guideFrame, "", [this]
        {
            clearPointerInteraction();
            guideStep_ = 0;
            rebuild();
        },
        { .tooltip = "重看操作導覽", .icon = Icon::Help, .iconSize = 24 });
    button("collapse", collapseFrame, "", resultAction(0),
        { .tooltip = "收起整備，欣賞場景；Q 再次開啟", .icon = Icon::Collapse, .iconSize = 24 });
    button("system", systemFrame, "", menu(&Controller::runSystemMenu),
        { .tooltip = "系統選單", .icon = Icon::Sliders, .iconSize = 24 });
}

void ChessPreparationScreen::pieceCard(const ChessSessionPiece& piece, UiRect frame, bool compact)
{
    pieceCards_.push_back({piece, frame, compact});
    const auto* role = session_.content().role(piece.roleId);
    assert(role);
    if (replacementIncomingId_ >= 0)
    {
        auto& card = addControl(*controls_, std::format("piece:{}", piece.instanceId), frame,
            [this, outgoing = piece.instanceId](UiFlow ui)
            {
                const int incoming = std::exchange(replacementIncomingId_, -1);
                requestAction(ui, chessPreparationReplacement(session_.state(), incoming, outgoing), "已替換出戰");
            });
        card.setEnabled(piece.deployed);
        return;
    }
    const int tier = session_.content().effectiveTier(piece.roleId, session_.state().backboneConvertedRoleId);
    auto& card = addControl(*controls_, std::format("piece:{}", piece.instanceId), frame,
        [this, id = piece.instanceId] { inspect({.instanceId = id}); },
        {.tooltip = std::format("{} {} · {}；{}{}{}", role->Name, chessStars(piece.star), chessPieceCostLabel(role->Cost, tier),
            singleClickMovement_ ? "單擊" : "雙擊", piece.deployed ? "下陣" : "上陣",
            piece.deployed ? "，拖曳排序或移至候補" : "，或拖曳至出戰")});
    card.avatarSource = AvatarSource{
        piece.deployed ? AvatarSource::Kind::Lineup : AvatarSource::Kind::Bench, piece.instanceId, role->HeadID};
    card.shortcut = [this, id = piece.instanceId](UiFlow ui) { movePiece(ui, id); };
    for (const auto& [equipment, itemFrame] : pieceEquipmentFrames(pieceCards_.back(), frame))
    {
        const auto& item = session_.state().equipmentInventory.at(equipment);
        auto& gear = addControl(*controls_, std::format("piece-gear:{}:{}", piece.instanceId, equipment), itemFrame,
            [this, id = piece.instanceId, equipment, type = equipmentDefinition(session_.content(), item.itemId)->equipType] {
                navigate({.view = View::Equipment, .selection = {.instanceId = id}, .equipmentId = equipment, .equipmentType = type});
                pinEquipment(equipment);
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
    if (replacementIncomingId_ >= 0 && piece.deployed)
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
        if (cost != role->Cost)
            label(chessPieceCostLabel(role->Cost, cost), 14, frame.x + portraitSize + 10,
                portraitY + 27, tier, frame.w - portraitSize - 16);
        // Keep stars along the bottom edge of the portrait and equipment in the bottom-right so 3-star badges and 2 items never overlap.
        const UiRect stars{ frame.x + 6, portraitY + portraitSize - 16, portraitSize, 18 };
        fill(stars, {25, 23, 22, 190}, 3);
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
        asset("item", session_.content().item(item.itemId)->id,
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

void ChessPreparationScreen::roster()
{
    panel(team_);
    panel(bench_);
    const int deployed = static_cast<int>(std::ranges::count(observation_.roster, true, &ChessSessionPiece::deployed));
    const auto deployedLabel = std::format("出戰 {}/", deployed);
    const auto capacityLabel = std::to_string(observation_.maximumDeployment);
    const int capacityX = team_.x + 12 + Font::getTextDrawSize(deployedLabel) * 12;
    const int capacityWidth = Font::getTextDrawSize(capacityLabel) * 12;
    const Color deploymentColor = observation_.deploymentOverflow > 0 ? negative : gold;
    const Color capacityColor = observation_.deploymentOverflow > 0 ? negative
        : observation_.deploymentBonus > 0 ? positive : gold;
    auto& capacityControl = button("deployment-info", { team_.x + 6, team_.y + 4, capacityX + capacityWidth - team_.x, 40 }, "", openPage(View::Level));
    auto& capacityTooltip = capacityControl.tooltipRows;
    capacityTooltip.push_back({.text = std::format("等級名額 {}", observation_.baseDeployment)});
    if (observation_.deploymentBonus > 0)
    {
        capacityTooltip.push_back({.text = std::format("{} +{} · 出戰上限 {}",
            observation_.deploymentBonusSources.front(), observation_.deploymentBonus, observation_.maximumDeployment),
            .tone = PanelTextTone::Effect});
    }
    if (observation_.deploymentOverflow > 0)
        capacityTooltip.push_back({.text = std::format("超出 {} 名；恢復羈絆或減少出戰人數後即可開戰", observation_.deploymentOverflow)});
    {
        auto recording = UIRenderer::getInstance()->record(capacityControl.content);
        text(deployedLabel, team_.x + 12, team_.y + 14, 24, deploymentColor);
        text(capacityLabel, capacityX, team_.y + 14, 24, capacityColor);
    }
    auto combos = chessPreparationCombos(session_.state(), session_.content());
    std::erase_if(combos, [](const auto& combo) { return !combo.progress.active; });
    constexpr int columns = 8;
    constexpr int capacity = columns * 2;
    const UiRect chips{ team_.x + 174, team_.y + 4, team_.w - 186, 80 };
    const int visible = std::min(capacity, static_cast<int>(combos.size()));
    for (int i = 0; i < visible; ++i)
    {
        const auto chip = UiGeometry::gridCell(chips, i, columns, 2, { 4, 0 });
        if (i == capacity - 1 && static_cast<int>(combos.size()) > capacity)
        {
            button("combo-overflow", chip, std::format("+{}", combos.size() - i), comboAction(),
                { .tooltip = "查看其餘已啟動羈絆", .icon = Icon::More });
            break;
        }
        const auto& [definition, progress] = combos[i];
        const auto& combo = *definition;
        const bool grantsCapacity = std::ranges::contains(observation_.deploymentBonusSources, combo.name);
        ChessComboBadge badge(combo, progress);
        auto& target = button(std::format("combo-chip:{}", combo.id), chip, {}, comboAction(combo.id));
        target.tooltipBelow = true;
        target.tooltipRows = std::move(badge.tooltip);
        auto recording = UIRenderer::getInstance()->record(target.content);
        badge.draw(chip, 22, grantsCapacity);
    }
    button("all-combos", { team_.x + 8, team_.y + 44, 150, 40 }, std::format("啟動 {} ›", combos.size()), comboAction(),
        { .tooltip = "查看全部羈絆與門檻，包含尚未啟動的羈絆", .icon = Icon::Link });
    if (combos.empty()) text("尚無羈絆啟動", team_.x + 186, team_.y + 18, 18, muted);
    const int cardColumns = std::max(deployed, observation_.maximumDeployment) == 11 ? 6 : 5;
    lineupDropArea_ = UiGeometry::inset(team_, 12);
    UiGeometry::takeTop(lineupDropArea_, 76);
    lineupSlots_.clear();
    const int slots = std::max(deployed, observation_.maximumDeployment);
    auto visibleFormation = rosterOrder_.deployed;
    visibleFormation.resize(slots, -1);
    const int cardRows = slots > cardColumns ? 2 : 1;
    for (int slot = 0; slot < slots; ++slot)
    {
        const auto frame = UiGeometry::gridCell(lineupDropArea_, slot, cardColumns, cardRows, { 8, 8 });
        lineupSlots_.push_back(frame);
        const int id = visibleFormation[slot];
        if (id >= 0) pieceCard(session_.state().roster.at(id), frame, false);
        else
        {
            fill(frame, { 12, 11, 10, 32 }, 4);
        }
    }
    const auto& bench = rosterOrder_.bench;
    const int pages = std::max(1, (static_cast<int>(bench.size()) + 9) / 10);
    benchPage_ = std::clamp(benchPage_, 0, pages - 1);
    text(std::format("候補  {}/{}", bench.size(), session_.content().balance().benchSize), bench_.x + 12, bench_.y + 14, 24, gold);
    button("single-click", { bench_.x + 190, bench_.y + 4, 46, 40 }, "", [this]
        {
            singleClickMovement_ = !singleClickMovement_;
            clicks_.reset();
            auto settings = SystemSettings::getInstance()->snapshot();
            settings.preparationSingleClick = singleClickMovement_;
            SystemSettings::getInstance()->update(settings);
            rebuild();
        },
        { .tooltip = "開啟後單擊上陣或下陣；目的地滿員時無法移動；關閉則單擊查看、雙擊移動", .selected = singleClickMovement_, .icon = Icon::Transfer });
    button("bench-names", { bench_.x + bench_.w - 58, bench_.y + 4, 46, 40 }, "", [this]
        {
            benchNames_ = !benchNames_;
            rebuild();
        },
        { .tooltip = benchNames_ ? "隱藏候補姓名" : "顯示候補姓名", .selected = benchNames_, .icon = Icon::Eye });
    if (pages > 1)
    {
        button("bench-prev", { bench_.x + bench_.w - 170, bench_.y + 4, 46, 40 }, "", [this]
            {
                --benchPage_;
                rebuild();
            },
            { .tooltip = "上一頁候補", .enabled = benchPage_ > 0, .icon = Icon::Left });
        button("bench-next", { bench_.x + bench_.w - 114, bench_.y + 4, 46, 40 }, "", [this]
            {
                ++benchPage_;
                rebuild();
            },
            { .tooltip = "下一頁候補", .enabled = benchPage_ + 1 < pages, .icon = Icon::Right });
    }
    benchDropArea_ = UiGeometry::inset(bench_, 12);
    UiGeometry::takeTop(benchDropArea_, 36);
    for (int slot = 0; slot < 10; ++slot)
    {
        const auto frame = UiGeometry::gridCell(benchDropArea_, slot, 10, 1, { 8, 0 });
        const int index = benchPage_ * 10 + slot;
        if (index < static_cast<int>(bench.size())) pieceCard(session_.state().roster.at(bench[index]), frame, true);
        else
        {
            fill(frame, { 12, 11, 10, 24 }, 4);
        }
    }
}

void ChessPreparationScreen::shop()
{
    panel(shop_);
    text("商店", shop_.x + 12, shop_.y + 16, 24, gold);
    auto& refresh = button("refresh", { shop_.x + shop_.w - 228, shop_.y + 6, 140, 44 }, observation_.freeShopRefreshAvailable ? "免費" : std::format("${}", session_.content().balance().refreshCost),
        command({.type = ChessActionType::RefreshShop}, "商店已刷新"),
        {.tooltip = "刷新商店", .icon = Icon::Refresh, .touchConfirmation = true});
    if (observation_.freeShopRefreshAvailable)
    {
        refresh.attention = chessShopRowOutlineStyle(ChessShopRowEmphasis::Merge).color;
    }
    button("lock", {shop_.x + shop_.w - 76, shop_.y + 6, 64, 44}, "",
        command({.type = ChessActionType::SetShopLocked, .value = !observation_.shopLocked},
            observation_.shopLocked ? "商店已解鎖" : "商店已鎖定"),
        {.tooltip = "鎖定商店", .selected = observation_.shopLocked, .icon = Icon::Lock});
    const int pages = std::max(1, (static_cast<int>(observation_.shop.size()) + 5) / 6);
    shopPage_ = std::clamp(shopPage_, 0, pages - 1);
    if (pages > 1)
        button("shop-page", { shop_.x + 244, shop_.y + 6, 112, 44 }, std::format("商店 {}/{} >", shopPage_ + 1, pages), [this, pages]
            {
                shopPage_ = (shopPage_ + 1) % pages;
                rebuild();
            });
    const int columns = std::max(1, std::min(6, static_cast<int>(observation_.shop.size())));
    auto offers = UiGeometry::inset(shop_, 12, 10);
    UiGeometry::takeTop(offers, 42);
    for (int column = 0; column < columns; ++column)
    {
        const int slot = shopPage_ * 6 + column;
        if (slot >= static_cast<int>(observation_.shop.size())) break;
        const auto& offer = observation_.shop[slot];
        const auto frame = UiGeometry::gridCell(offers, column, columns, 1, { 8, 0 });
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
        auto& offerControl = button(std::format("offer:{}:{}", slot, offer.roleId), { frame.x, frame.y, frame.w, frame.h - 40 }, { }, [this, slot, id = offer.roleId] { inspect({.shopSlot = slot, .shopRoleId = id}); },
            { .tooltip = std::format("{} · {}；雙擊購買，或拖曳至出戰／候補", role->Name, chessPieceCostLabel(role->Cost, offer.tier)), .selected = page_.selection.shopSlot == slot, .treatment = Treatment::Surface });
        offerControl.avatarSource = AvatarSource{AvatarSource::Kind::Shop, slot, role->HeadID};
        offerControl.shortcut = [this, slot](UiFlow ui)
        {
            buy(ui, slot);
        };
        {
            auto recording = UIRenderer::getInstance()->record(offerControl.content);
            image("head", role->HeadID, { frame.x + 12, frame.y + 2, frame.w - 24, frame.h - 66 });
            if (Save::getInstance()->chessFavorites().contains(role->ID))
                icon(Icon::BookmarkFilled, {frame.x + 7, frame.y + 26, 22, 22}, gold);
            if (offer.tier != role->Cost)
            {
                const UiRect badge{frame.x + 6, frame.y + 6, 62, 19};
                fill(badge, panelFill, 3);
                text(chessPieceCostLabel(role->Cost, offer.tier), badge.x + 3, badge.y + 2, 14, tier, badge.w - 6);
            }
            const int nameWidth = std::min(frame.w - 16, Font::getTextDrawSize(role->Name) * 9);
            text(role->Name, frame.x + (frame.w - nameWidth) / 2, frame.y + frame.h - 62, 18, tier, nameWidth);
            if (emphasis == ChessShopRowEmphasis::Merge)
                icon(Icon::Up, { frame.x + frame.w - 24, frame.y + 5, 18, 18 }, gold);
        }
        shopCards_.push_back({ frame, tier, emphasisStyle, banned });
        const std::string reason = analysis.purchaseError == ChessRuleErrorCode::InsufficientGold ? "金錢不足"
            : analysis.purchaseError == ChessRuleErrorCode::BenchFull ? "候補已滿" : "購買";
        const bool affordable = analysis.purchaseError == ChessRuleErrorCode::None;
        button(std::format("buy:{}", slot), { frame.x, frame.y + frame.h - 40, frame.w, 40 }, std::to_string(analysis.goldCost), [this, slot](UiFlow ui)
            {
                buy(ui, slot);
            },
            { .tooltip = reason == "購買" ? "購買此棋子" : reason, .enabled = affordable, .color = gold, .icon = Icon::Coin, .iconSize = 24 });
    }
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

void ChessPreparationScreen::pieceInspector()
{
    if (replacementIncomingId_ >= 0)
    {
        const int x = inspector_.x + 12, y = inspector_.y + 16, width = inspector_.w - 24;
        const auto& incoming = session_.state().roster.at(replacementIncomingId_);
        const auto* role = session_.content().role(incoming.roleId);
        assert(role);
        text("替換出戰", x, y, 24, gold);
        image("head", role->HeadID, {x, y + 46, 48, 48});
        text(std::format("換入 {}", role->Name), x + 58, y + 58, 20, ink, width - 58);
        text("點選要換下的棋子", x, y + 112, 18, context, width);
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
        text("檢視器", x, y + 4, 24, gold);
        prose(paragraph("選擇出戰、候補或商店的棋子，查看屬性、武學與羈絆"), {x, y + 64, width, 160});
        button("empty-equipment", { x, y + 250, width, 52 }, "裝備行囊", openPage(View::Equipment),
            { .icon = Icon::Bag });
        button("empty-combos", { x, y + 314, width, 52 }, "羈絆一覽", comboAction(),
            { .icon = Icon::Link });
        return;
    }
    const auto character = buildChessCharacterPresentation(
        session_.content(), session_.state(), roleId, piece ? piece->star : 1,
        piece ? piece->instanceId : -1, piece ? ChessCharacterContext::Owned : ChessCharacterContext::Shop);
    const bool showTraining = !page_.character.expanded && piece && session_.state().talent == ChessTalentId::LateBloomer
        && (!session_.state().lateBloomerSelectionUsed || piece->lateBloomerChosen);
    const int detailWidth = (width - 12) / 2;
    const std::optional<UiRect> navigationFrame = showTraining ? std::optional(UiRect{ x, inspector_.y + inspector_.h - 120, detailWidth, 44 }) : std::nullopt;
    ChessInspectorActions actions{.combo = [this](int id) { return comboAction(id); },
        .refresh = [this] { rebuild(); }, .favoriteChanged = [this] { rebuild(); }};
    if (piece) actions.equip = [this](int slot) {
        navigate({.view = View::Equipment, .selection = page_.selection, .equipmentType = slot});
    };
    auto content = composeChessCharacterInspector(character, {inspector_.x, inspector_.y, inspector_.w, inspector_.h - 64},
        page_.character, std::move(actions), navigationFrame);
    for (auto& control : content.controls)
    {
        const bool bookmark = control.icon == Icon::Bookmark || control.icon == Icon::BookmarkFilled;
        auto& target = button(std::format("character:{}:{}", roleId, control.key), control.frame,
            std::move(control.label), std::move(control.activate),
            {.tooltip = std::move(control.tooltip), .selected = control.selected,
                .treatment = control.action || bookmark ? Treatment::Action : Treatment::Quiet,
                .color = bookmark && control.selected ? gold : ink, .icon = control.icon, .iconSize = bookmark ? 20 : 36});
        if (control.equipmentSlot)
            target.equipmentId = *control.equipmentSlot == 0 ? piece->weaponInstanceId : piece->armorInstanceId;
        target.infoCard = std::move(control.infoCard);
        target.content = std::move(control.drawing);
    }
    UIRenderer::getInstance()->draw(content.drawing);
    addGlossary(content.glossaryMarks, std::format("character:{}:{}:{}", roleId, page_.character.section, page_.character.entry));
    const int bottom = inspector_.y + inspector_.h - 64;
    if (piece)
    {
        if (showTraining)
        {
            const int wins = session_.content().balance().talent(ChessTalentId::LateBloomer).evolutionWins;
            const auto label = !piece->lateBloomerChosen ? std::string("晚成培養")
                : piece->star == 4 ? std::string("已突破四星")
                : std::format("培養 {}/{}", std::min(piece->fightsWon, wins), wins);
            button("late-bloomer", { x + detailWidth + 12, bottom - 56, width - detailWidth - 12, 44 }, label, [this, id = piece->instanceId](UiFlow ui) -> UiTask<void>
                {
                    co_await train(ui, id);
                },
                { .tooltip = chessLateBloomerSelectionDescription(session_.content(), *piece), .enabled = !piece->lateBloomerChosen, .treatment = Treatment::Action });
        }
        const int price = ChessManagementRules::pieceValue(session_.state(), session_.content(), piece->roleId, piece->star);
        const int actionWidth = piece->deployed ? width - 136 : (width - 16) / 3;
        button("deployment", { x, bottom, actionWidth, 52 }, piece->deployed ? "下陣" : "上陣",
            command(chessPreparationDeployment(session_.state(), piece->instanceId), piece->deployed ? "棋子已撤回候補" : "棋子已上陣"),
            { .treatment = Treatment::Action });
        if (!piece->deployed)
            button("replace", { x + actionWidth + 8, bottom, actionWidth, 52 }, "替換出戰", [this, id = piece->instanceId]
                {
                    replacementIncomingId_ = id;
                    clicks_.reset();
                    rebuild(std::format("piece:{}", rosterOrder_.deployed.front()));
                },
                { .enabled = observation_.deployedCount > 0, .treatment = Treatment::Action });
        const int sellX = piece->deployed ? x + width - 124 : x + 2 * (actionWidth + 8);
        button(std::format("sell:{}", piece->instanceId), {sellX, bottom, x + width - sellX, 52}, std::format("出售 {}金", price),
            command({.type = ChessActionType::SellChess, .chessInstanceId = piece->instanceId}, "棋子已出售，裝備已回到行囊"),
            {.tooltip = "再點一次出售，裝備回到行囊", .treatment = Treatment::Action,
                .confirmationLabel = std::format("確認 {}金", price)});
    }
    else
    {
        const auto analysis = queryChessShopSlot(session_.state(), session_.content(), page_.selection.shopSlot);
        button("inspector-buy", { x + 116, bottom, width - 116, 52 }, std::format("購買 {} 金", analysis.goldCost), [this, slot = page_.selection.shopSlot](UiFlow ui)
            {
                buy(ui, slot);
            },
            { .tooltip = "購買此棋子", .enabled = analysis.purchaseError == ChessRuleErrorCode::None, .treatment = Treatment::Action });
        const ChessAction action{.type = ChessActionType::AddBan, .roleId = roleId};
        const auto error = ChessManagementRules::validate(session_.state(), session_.content(), action);
        button(std::format("inspector-ban:{}", roleId), { x, bottom, 108, 52 }, "封禁", command(action),
            { .tooltip = error == ChessRuleErrorCode::RoleAlreadyBanned ? "本局已封禁此角色" : error == ChessRuleErrorCode::BanLimitReached ? "封禁名額已滿；升級可增加名額" :
                                                                                                                                              "再點一次永久封禁",
                .enabled = error == ChessRuleErrorCode::None,
                .treatment = Treatment::Action, .confirmationLabel = "確認封禁" });
    }
}

void ChessPreparationScreen::pager(UiRect frame, int pages, std::string caption)
{
    page_.index = std::clamp(page_.index, 0, pages - 1);
    if (pages == 1) return;

    auto next = UiGeometry::takeRight(frame, 44, 8);
    auto previous = UiGeometry::takeRight(frame, 44, 8);
    if (caption.empty()) caption = std::format("{} / {}", page_.index + 1, pages);
    text(caption, frame.x, frame.y + 13, Type::body, muted, frame.w);
    auto turn = [this](int step) {
        return [this, step] {
            page_.index += step;
            if (page_.view == View::Equipment) page_.equipmentId = -1;
            rebuild();
        };
    };
    button("page-prev", previous, "", turn(-1), {.tooltip = "上一頁", .enabled = page_.index > 0, .icon = Icon::Left});
    button("page-next", next, "", turn(1), {.tooltip = "下一頁", .enabled = page_.index + 1 < pages, .icon = Icon::Right});
}

void ChessPreparationScreen::prose(const std::vector<PanelTextSourceRow>& rows, UiRect frame)
{
    const auto layout = layoutPanelText(rows, frame.w, 19, true);
    const auto pages = paginatePanelText(layout, layout.height <= frame.h ? frame.h : frame.h - 48);
    pager(UiGeometry::takeBottom(frame, 44), int(pages.size()));
    addGlossary(drawChessTermLines(pages[page_.index], frame.x, frame.y),
        std::format("prose:{}:{}", static_cast<int>(page_.view), page_.neigongId));
}

void ChessPreparationScreen::addGlossary(std::span<const ChessTermMark> marks, const std::string& key)
{
    for (const auto& mark : marks)
    {
        auto& term = addControl(*controls_, std::format("glossary:{}:{}:{}", key, mark.sourceRow, mark.sourceOffset),
            mark.frame, chessGlossaryAction(mark.frame, mark.topic));
        glossaryTargets_.push_back({mark.topic, &term});
    }
}

void ChessPreparationScreen::equipmentInspector()
{
    auto body = UiGeometry::inset(inspector_, 12);
    const auto equipFrame = UiGeometry::takeBottom(body, 52);
    const auto identity = UiGeometry::takeTop(body, 76, 12);
    const int x = identity.x, y = identity.y, width = identity.w;
    text("裝備", x, y + 8, 24, gold);
    button("equipment-catalog", { x + width - 144, y - 4, 52, 44 }, "", menu(&Controller::showEquipmentInventory),
        { .tooltip = "裝備圖鑑／神兵商店", .icon = Icon::More });
    const auto* target = rosterPiece(session_.state(), page_.selection.instanceId);
    if (target)
    {
        const auto* role = session_.content().role(target->roleId);
        image("head", role->HeadID, {x, y + 40, 40, 44});
        text("為" + role->Name + "選擇" + chessEquipmentTypeName(page_.equipmentType), x + 48, y + 54, 20, ink, width - 52);
    }
    else text("點選出戰或候補棋子，選擇持有人", x, y + 52, 20, muted, width);
    const auto filters = UiGeometry::takeTop(body, 44, 8);
    for (int type = 0; type < 2; ++type)
        button(std::format("gear-filter:{}", type), UiGeometry::gridCell(filters, type, 2, 1, { 8, 0 }), chessEquipmentTypeName(type), [this, type]
            {
                page_.equipmentType = type;
                page_.equipmentId = -1;
                page_.index = 0;
                rebuild();
            },
            { .selected = page_.equipmentType == type });
    std::vector<const ChessEquipmentInstance*> inventory;
    for (const auto& [id, equipment] : session_.state().equipmentInventory)
        if (equipmentDefinition(session_.content(), equipment.itemId)->equipType == page_.equipmentType) inventory.push_back(&equipment);
    std::stable_sort(inventory.begin(), inventory.end(), [&](const auto* left, const auto* right) {
        const bool leftAvailable = left->assignedChessInstanceId < 0;
        const bool rightAvailable = right->assignedChessInstanceId < 0;
        if (leftAvailable != rightAvailable) return leftAvailable;
        return chessEquipmentMenuOrderLess({true, equipmentDefinition(session_.content(), left->itemId)->tier, left->itemId},
            {true, equipmentDefinition(session_.content(), right->itemId)->tier, right->itemId});
    });
    constexpr int columns = 3;
    constexpr int rows = 3;
    constexpr int pageSize = columns * rows;
    constexpr int gap = 6;
    // Keep the 9-item overview; compact cards still leave room for the overflow footer, replace hint, and equip button.
    constexpr int cellHeight = 52;
    const auto grid = UiGeometry::takeTop(body, rows * cellHeight + (rows - 1) * gap, 8);
    const auto pagination = UiGeometry::takeTop(body, 44, 12);
    const int pages = std::max(1, (static_cast<int>(inventory.size()) + pageSize - 1) / pageSize);
    page_.index = std::clamp(page_.index, 0, pages - 1);
    const auto selected = std::ranges::find(inventory, page_.equipmentId, &ChessEquipmentInstance::instanceId);
    if (selected != inventory.end()) page_.index = static_cast<int>(selected - inventory.begin()) / pageSize;
    else page_.equipmentId = inventory.empty() ? -1 : inventory[page_.index * pageSize]->instanceId;
    if (inventory.empty())
        text(std::format("尚無{}；可從關卡獎勵或神兵商店取得，再回到這裡裝備", chessEquipmentTypeName(page_.equipmentType)),
            x, grid.y + 16, 20, muted, width, 4);
    for (int slot = 0; slot < pageSize; ++slot)
    {
        const int index = page_.index * pageSize + slot;
        if (index >= static_cast<int>(inventory.size())) break;
        const auto& equipment = *inventory[index];
        const auto* item = session_.content().item(equipment.itemId);
        const auto* definition = equipmentDefinition(session_.content(), equipment.itemId);
        const auto frame = UiGeometry::gridCell(grid, slot, columns, rows, { gap, gap });
        auto& equipmentControl = button(std::format("equipment:{}", equipment.instanceId), frame, { }, [this, id = equipment.instanceId]
            {
                page_.equipmentId = id;
                rebuild();
            },
            { .tooltip = item->name, .selected = page_.equipmentId == equipment.instanceId, .treatment = Treatment::Surface });
        equipmentControl.equipmentId = equipment.instanceId;
        if (target && equipment.assignedChessInstanceId != target->instanceId)
        {
            equipmentControl.shortcut = equip(equipment.instanceId);
        }
        auto recording = UIRenderer::getInstance()->record(equipmentControl.content);
        image("item", item->id, {frame.x + 8, frame.y + 4, frame.w - 16, 28});
        text(item->name, frame.x + 4, frame.y + 34, 16, chessRewardTierColor(definition->tier), frame.w - 8);
        fill({ frame.x + 2, frame.y + 6, 2, frame.h - 12 }, chessRewardTierColor(definition->tier));
        if (equipment.assignedChessInstanceId >= 0)
            text("裝", frame.x + frame.w - 19, frame.y + 5, 16, equipmentContext);
    }
    if (pages > 1)
        pager(pagination, pages, std::format("{}–{} / {} 件", page_.index * pageSize + 1,
            std::min((page_.index + 1) * pageSize, int(inventory.size())), inventory.size()));
    else if (!inventory.empty())
        text(std::format("{} 件 · 選擇後按{}", inventory.size(), target ? "下方裝備" : "棋子以裝備"), x, pagination.y + 14, 17, muted, width);
    const auto* equipment = equipmentInstance(session_.state(), page_.equipmentId);
    if (equipment)
    {
        const auto details = UiGeometry::takeTop(body, 52, 4);
        const auto metadata = chessEquipmentMetadata(session_.content(), equipment->itemId);
        auto& effects = button("equipment-effects", details, { }, [this]
            {
                pinEquipment(page_.equipmentId);
            },
            { .tooltip = "完整效果與專屬加成" });
        effects.equipmentId = page_.equipmentId;
        const auto* wearer = rosterPiece(session_.state(), equipment->assignedChessInstanceId);
        {
            auto recording = UIRenderer::getInstance()->record(effects.content);
            text(metadata.name, x, details.y + 4, 20, chessRewardTierColor(metadata.tier), width - 36);
            icon(Icon::Right, { x + width - 24, details.y + 18, 16, 16 }, muted);
            if (wearer)
            {
                const auto* role = session_.content().role(wearer->roleId);
                icon(Icon::Link, { x, details.y + 30, 16, 16 }, muted);
                text(role->Name, x + 24, details.y + 30, 17, muted, width - 60);
            }
            else
            {
                icon(Icon::Bag, { x, details.y + 30, 16, 16 }, muted);
                text("行囊", x + 24, details.y + 30, 17, muted);
            }
        }
        if (target && body.h >= 20)
        {
            const int oldId = page_.equipmentType == 0 ? target->weaponInstanceId : target->armorInstanceId;
            if (oldId >= 0 && oldId != page_.equipmentId)
                text("替下：" + chessItemDisplayName(session_.content(), session_.state().equipmentInventory.at(oldId).itemId),
                    x, std::min(body.y, equipFrame.y - 22), 16, muted, width);
        }
        const bool equipped = wearer && target && wearer->instanceId == target->instanceId;
        button("equip", equipFrame, equipped ? "已裝備" : target ? std::format("{}給{}", wearer ? "轉交" : "裝備", session_.content().role(target->roleId)->Name) :
                                                              "先選擇持有人",
            equip(page_.equipmentId),
            { .tooltip = equipped ? "" : wearer ? "轉交給所選棋子" :
                                                  "裝備給所選棋子",
                .enabled = target && !equipped,
                .treatment = Treatment::Action });
    }
}

void ChessPreparationScreen::informationInspector()
{
    const int x = inspector_.x + 12, y = inspector_.y + 12, width = inspector_.w - 24;
    const auto& cfg = session_.content().balance();
    const auto fact = [&](const std::string& label, const std::string& value, int top, Color color) {
        text(label, x, top, 17, muted, width / 2);
        text(value, x + width / 2, top, 19, color, width / 2);
    };
    const auto divider = [&](int top)
    {
        fill({ x, top, width, 1 }, ChessUiStyle::line);
    };
    if (page_.view == View::Economy)
    {
        text("金幣與利息", x, y + 8, 22, gold, width - 88);
        text("目前金幣", x, y + 64, 18, muted);
        icon(Icon::Coin, {x, y + 90, 28, 28}, gold);
        text(std::to_string(observation_.money), x + 40, y + 86, 32, gold);
        divider(y + 134);
        text("利息", x, y + 154, 24, gold);
        fact("本輪利息", std::format("+{} 金", observation_.interestGold), y + 190, gold);
        fact("計算比例", std::format("{}% · 上限 {} 金", cfg.interestPercent, observation_.maximumInterestGold), y + 226, muted);
        if (observation_.nextInterestThreshold)
        {
            fact("下一檔存款", std::format("{} 金", *observation_.nextInterestThreshold), y + 262, gold);
            fact("還需保留", std::format("{} 金", *observation_.nextInterestThreshold - observation_.money), y + 298, context);
        }
        else text(cfg.interestPercent > 0 ? "已達利息上限" : "本難度不計利息", x, y + 266, 20, muted, width);
        divider(y + 336);
        text("預計勝利收入", x, y + 356, 24, gold);
        fact("基本獎勵", std::format("+{} 金", observation_.projectedBaseVictoryGold), y + 392, gold);
        fact("利息", std::format("+{} 金", observation_.interestGold), y + 428, gold);
        divider(y + 460);
        fact("合計", std::format("+{} 金", observation_.projectedVictoryIncome), y + 480, positive);
        return;
    }
    if (page_.view == View::Level)
    {
        const bool canLevel = observation_.level < cfg.maxLevel;
        const int buyBtnTop = inspector_.y + inspector_.h - 60;
        text("等級與經驗", x, y + 6, 22, gold, width - 88);
        text(std::format("等級 {}", observation_.level + 1), x, y + 52, 26, context);
        text(canLevel ? std::format("經驗 {} / {}", observation_.experience, observation_.experienceForNextLevel) : "已達最高等級",
            x, y + 88, 17, context, width);
        divider(y + 116);
        fact("出戰上限", std::format("{} + {} = {} 名", observation_.baseDeployment, observation_.deploymentBonus, observation_.maximumDeployment), y + 130, positive);
        if (canLevel)
        {
            const auto deployment = buildChessBuyExpDeploymentPreview(session_.state(), session_.content());
            fact("下一級出戰", std::format("{} 名", deployment.next.value_or(deployment.current)), y + 162, positive);
        }
        text("商店階級機率", x, y + 204, 22, gold);
        text("階級", x, y + 238, 17, muted);
        text("目前", x + 112, y + 238, 17, muted);
        text(canLevel ? "下一級" : "已滿級", x + 222, y + 238, 17, muted);
        const int tableTop = y + 266;
        const int availableHeight = (canLevel ? buyBtnTop - 8 : inspector_.y + inspector_.h - 12) - tableTop;
        const int rowStep = std::clamp(availableHeight / 5, 24, 32);
        for (int tier = 0; tier < 5; ++tier)
        {
            const auto color = chessPieceTierColor(tier + 1);
            const int top = tableTop + tier * rowStep;
            text(std::format("{}費", tier + 1), x, top, 18, color);
            text(std::format("{}%", cfg.shopWeights[observation_.level][tier]), x + 112, top, 18, color);
            text(canLevel ? std::format("{}%", cfg.shopWeights[observation_.level + 1][tier]) : "—", x + 222, top, 18, canLevel ? color : muted);
        }
        if (canLevel)
        {
            button("experience", { x, buyBtnTop, width, 48 }, std::format("{} 金 → +{} 經驗", cfg.buyExpCost, cfg.buyExpAmount),
                command({.type = ChessActionType::BuyExp}, "已購買經驗"),
                {.tooltip = "購買經驗", .icon = Icon::Cultivation, .touchConfirmation = true});
        }
        return;
    }
    if (page_.view == View::Talent)
    {
        text("天賦 · " + observation_.talentName, x, y + 8, 22, gold, width - 88);
        const auto& content = session_.content();
        if (observation_.talent == ChessTalentId::Alliance)
        {
            const int id = observation_.selectedTalentComboId;
            text(id < 0 ? "尚未選擇加點羈絆" : "已加點 · " + comboDefinition(content, id).name,
                x, y + 38, Type::body, id < 0 ? muted : context, width);
        }
        if (observation_.talent == ChessTalentId::Backbone)
        {
            const int id = observation_.backboneConvertedRoleId;
            text(id < 0 ? "已維持原棋池" : std::format("已轉換 · {}  {} → {}費",
                content.role(id)->Name, content.role(id)->Cost, content.effectiveTier(id, id)),
                x, y + 38, Type::body, context, width);
        }
        const auto presentation = buildChessTalentPresentation(cfg, observation_.talent);
        const bool shopUnlocked = ChessManagementRules::legendaryShopUnlocked(session_.state(), content);
        const bool canChoose = chessAllianceChoiceAvailable(session_.state(), content);
        UiRect table{x, y + 64, width, inspector_.h - 92 - (shopUnlocked || canChoose ? 64 : 0)};
        const auto metrics = measureChessTalentFactTable(presentation, width, Type::body);
        if (metrics.height <= table.h)
            drawChessTalentFactTable(presentation, x, table.y, metrics);
        else
        {
            const auto footer = UiGeometry::takeBottom(table, 44, 8);
            const auto pages = paginateChessTalentFacts(presentation, width, table.h, Type::body);
            pager(footer, int(pages.size()));
            const auto& page = pages[page_.index];
            drawChessTalentFactTable(page, x, table.y, measureChessTalentFactTable(page, width, Type::body));
        }
        if (canChoose)
            button("talent-combo", { x, inspector_.y + inspector_.h - 64, width, 52 }, "選擇加點羈絆", menu(&Controller::chooseReward),
                { .tooltip = "選定後永久生效，無法更換", .treatment = Treatment::Action, .color = gold, .icon = Icon::Spark });
        if (shopUnlocked)
            button("talent-shop", { x, inspector_.y + inspector_.h - 64, width, 52 }, "進入神兵商店", menu(&Controller::chooseLegendary),
                { .tooltip = "購買傳說裝備", .treatment = Treatment::Action, .color = gold, .icon = Icon::Sword });
    }
}

void ChessPreparationScreen::neigongInspector()
{
    const int x = inspector_.x + 12, y = inspector_.y + 12, width = inspector_.w - 24;
    std::vector<PanelTextSourceRow> rows;
    if (page_.view == View::Neigongs)
    {
        text("已獲得內功", x, y + 8, 24, gold);
        std::vector<const NeigongDef*> owned;
        for (const auto& ng : session_.content().neigong())
            if (session_.state().obtainedNeigongIds.contains(ng.magicId)) owned.push_back(&ng);
        if (owned.empty()) text("尚未獲得內功", x, y + 80, 18, muted);
        const int pages = std::max(1, (static_cast<int>(owned.size()) + 5) / 6);
        pager({x, inspector_.y + inspector_.h - 60, width, 44}, pages);
        for (int i = 0; i < 6 && page_.index * 6 + i < static_cast<int>(owned.size()); ++i)
        {
            const auto& ng = *owned[page_.index * 6 + i];
            UiRect frame{ x, y + 64 + i * 64, width, 56 };
            auto& neigong = button(std::format("neigong:{}", ng.magicId), frame, { }, openPage(View::Neigong, ng.magicId),
                { .tooltip = ng.name });
            auto recording = UIRenderer::getInstance()->record(neigong.content);
            image("item", ng.itemId, {frame.x + 6, frame.y + 4, 44, 46});
            text(ng.name, frame.x + 62, frame.y + 18, 18, chessRewardTierColor(ng.tier), width - 72);
        }
        return;
    }
    const auto& ng = neigongDefinition(session_.content(), page_.neigongId);
    text("內功詳情", x, y + 8, 24, gold);
    image("item", ng.itemId, {x, y + 64, 64, 64});
    text(ng.name, x + 78, y + 80, 22, chessRewardTierColor(ng.tier), width - 82, 2);
    rows = panelTextRowsForEffectDescription(describeGameplayEffects(ng.effects, EffectDescriptionStyle::Full));
    rows.insert(rows.begin(), {.text = "對所有成員自動生效", .spacingAfter = 12});
    prose(rows, {x, y + 152, width, inspector_.h - 180});
}

void ChessPreparationScreen::footer()
{
    const int warningHeight = observation_.deploymentOverflow > 0 ? 24 : 0;
    const int y = footer_.y + warningHeight + (footer_.h - warningHeight - 52) / 2;
    panel(footer_);
    if (warningHeight > 0)
        text("出戰加成已失效；恢復羈絆或減少出戰人數後即可開戰", footer_.x + 16, footer_.y + 4, 16, negative);
    constexpr int navigationWidth = 88;
    const auto slot = [x = footer_.x + 96, y](int index)
    {
        return UiRect{ x + index * (navigationWidth + 10), y + 4, navigationWidth, 44 };
    };
    const auto& readinessReason = observation_.deploymentReadinessReason;
    const bool ready = readinessReason.empty();
    const bool cleared = chessExpeditionProgress(session_.state(), session_.content()).allComplete();
    const bool earlySummary = cleared && !observation_.campaignComplete;
    button("expedition", slot(0), "遠征", menu(earlySummary ? &Controller::openExpeditionSummary : &Controller::chooseChallenge),
        { .tooltip = earlySummary ? "遠征戰績與再戰" : ready ? "遠征挑戰" : "遠征挑戰 · " + readinessReason,
          .enabled = earlySummary || ready, .icon = earlySummary ? Icon::Victory : Icon::Expedition, .iconSize = 24 });
    button("equipment", slot(1), "包", openPage(View::Equipment),
        { .tooltip = "裝備行囊", .icon = Icon::Bag, .iconSize = 24 });
    button("overview", slot(2), "鑑", menu(&Controller::showOverviewMenu),
        { .tooltip = "圖鑑 · 羈絆、棋子、內功與效果", .icon = Icon::Catalog, .iconSize = 24 });
    button("offline", slot(3), "演", menu(&Controller::showOfflineBattle),
        { .tooltip = ready ? "離線對戰" : "離線對戰 · " + readinessReason, .enabled = ready, .icon = Icon::Duel, .iconSize = 24 });
    button("reroll-enemy", slot(4), "改", menu(&Controller::showEnemyReroll),
        { .tooltip = "逆天改命：重抽下場敵軍，地圖可能不變", .icon = Icon::Dice, .iconSize = 24 });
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
    button("battle", primary, observation_.campaignComplete ? "已通關 · 遠征" : "進入戰鬥", menu(observation_.campaignComplete ? &Controller::chooseChallenge : &Controller::enterBattle),
        { .tooltip = ready ? "使用目前陣容出戰" : readinessReason, .enabled = ready, .treatment = Treatment::Primary });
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
    default: return false;
    }
}

void ChessPreparationScreen::guide()
{
    auto recording = UIRenderer::getInstance()->record(guide_->content);
    // Tutorial highlights real controls in management rather than building a separate demo board or dummy units.
    for (auto& control : controls())
        control.setEnabled(control.enabled() && guideAllows(control.key));
    const UiRect spotlight = guideStep_ == 1 ? UiRect{ team_.x, team_.y, team_.w, bench_.y + bench_.h - team_.y } : guideStep_ == 3 ? footer_ :
                                                                                                                                      shop_;
    const UiRect popup = guideStep_ == 1 ? shop_ : UiRect{ (bounds().w - 800) / 2, 154, 800, 242 };
    {
        // Cut out the live region being explained and dim the rest of the screen with the shared backdrop.
        fill({0, 0, bounds().w, spotlight.y}, canvasScrim);
        fill({0, spotlight.y, spotlight.x, spotlight.h}, canvasScrim);
        fill({spotlight.x + spotlight.w, spotlight.y, bounds().w - spotlight.x - spotlight.w, spotlight.h}, canvasScrim);
        fill({0, spotlight.y + spotlight.h, bounds().w, bounds().h - spotlight.y - spotlight.h}, canvasScrim);
        outline(spotlight, context, Spacing::panelCorner);
        outline({spotlight.x + 1, spotlight.y + 1, spotlight.w - 2, spotlight.h - 2}, context, Spacing::panelCorner);
        fill(popup, darkLabel, Spacing::panelCorner);
        outline(popup, gold, Spacing::panelCorner);
    }
    constexpr std::array titles{"點商店的金幣購買", "在出戰與候補之間移動", "刷新與鎖定商店", "準備好，就出戰"};
    constexpr std::array descriptions{
        "下方就是真正的商店；點肖像查看資料，點金幣價格直接購買\n有出戰空位時自動上陣，否則留在候補；這裡的操作會使用本局金幣",
        "單擊查看、雙擊移動；點候補列箭頭開啟單擊模式後，點棋子即可移動\n出戰或候補已滿時無法移入；先騰出目的地空位，再移動棋子",
        "刷新圖示旁的 $ 是花費；手機點兩下確認刷新；鎖頭亮起時，下一關保留這批棋子\n可以直接操作下方的真實按鈕，也可以按下一步繼續",
        "下方「包」開啟裝備行囊，「鑑」開啟圖鑑，「存」「讀」可存檔與讀檔\n手機長按圖示查看說明，放開不執行；右側「進入戰鬥」開始出戰，右上角可重看導覽" };
    text(titles[guideStep_], popup.x + 24, popup.y + 18, 24, gold);
    text(std::format("{} / 4", guideStep_ + 1), popup.x + popup.w - 118, popup.y + 22, 18, muted);
    button(*guide_, "guide-dismiss", { popup.x + popup.w - 52, popup.y + 10, 40, 40 }, "", [this]
        {
            finishGuide();
        },
        { .tooltip = "關閉教學", .icon = Icon::Close });
    const auto layout = layoutPanelText(paragraph(descriptions[guideStep_]), popup.w - 48, 20);
    for (const auto& row : layout.lines)
        text(row.text, popup.x + 24 + row.indentPixels, popup.y + 56 + row.y, row.fontSize, ink);
    const int bottom = popup.y + popup.h - 52;
    button(*guide_, "guide-close", { popup.x + 16, bottom, 104, 40 }, "結束導覽", [this]
        {
            finishGuide();
        });
    button(*guide_, "guide-prev", { popup.x + popup.w - 280, bottom, 112, 40 }, "上一步", [this]
        {
            --guideStep_;
            rebuild();
        },
        { .enabled = guideStep_ > 0 });
    button(*guide_, "guide-next", { popup.x + popup.w - 152, bottom, 128, 40 }, guideStep_ == 3 ? "開始整備" : "下一步", [this]
        {
            if (guideStep_ == 3)
            {
                finishGuide();
            }
            else
            {
                ++guideStep_;
                rebuild();
            }
        },
        { .treatment = Treatment::Primary });
    // Frame real price, mode, and common action buttons directly so players can match explanations to actual controls.
    for (const auto& control : controls())
    {
        const bool marked = guideStep_ == 0 ? control.key.starts_with("buy:")
            : guideStep_ == 1 ? control.key == "single-click"
            : guideStep_ == 2 ? control.key == "refresh" || control.key == "lock"
            : control.key == "equipment" || control.key == "save" || control.key == "load" || control.key == "battle";
        if (marked)
            outline(control.bounds(), context, 4);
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
        page_.selection = selection;
    else
    {
        page_ = {.selection = selection};
        history_.clear();
    }
    rebuild();
}

UiAction ChessPreparationScreen::equip(int equipmentId)
{
    return command({.type = ChessActionType::Equip, .targetChessInstanceId = page_.selection.instanceId,
        .equipmentInstanceId = equipmentId}, "已裝備");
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
        rebuild();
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
    notice_ = result.accepted ? message : result.description;
    if (action.type == ChessActionType::SetDeployment || action.type == ChessActionType::BuyShopSlot)
    {
        if (result.error == ChessRuleErrorCode::BenchFull) notice_ = "候補已滿，請先騰出候補空位";
        if (result.error == ChessRuleErrorCode::DeploymentLimitExceeded) notice_ = "出戰已滿，請先讓出戰棋子下陣或提高出戰上限";
    }
    const auto* control = findControl(focusKey());
    noticeAnchor_ = control ? control->bounds() : inspector_;
    noticeUntil_ = Engine::getTicks() + (result.accepted ? 2080 : 4000);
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
        benchPage_ = piece.deployed ? 0 : int(std::ranges::find(bench, *destination) - bench.begin()) / 10;
        if (!arrivalMerged_)
        {
            const auto* offer = findControl(std::format("offer:{}:{}", action.shopSlot, piece.roleId));
            assert(offer);
            origins.emplace(*destination, offer->bounds());
        }
    }
    rebuild();
    if (animate) animateCardsFrom(origins);
}

void ChessPreparationScreen::buy(UiFlow& ui, int slot, ChessPurchaseDestination destination)
{
    requestAction(ui, {.type = ChessActionType::BuyShopSlot, .shopSlot = slot, .purchaseDestination = destination}, {});
}

void ChessPreparationScreen::movePiece(UiFlow& ui, int id)
{
    page_.selection.selectPiece(id);
    page_.character = {};
    requestAction(ui, chessPreparationDeployment(session_.state(), id),
        session_.state().roster.at(id).deployed ? "棋子已撤回候補" : "棋子已上陣");
}

void ChessPreparationScreen::draw()
{
    UIRenderer::getInstance()->draw(content_);
}

void ChessPreparationScreen::layout()
{
    const bool moving = std::ranges::any_of(cardMotions_,
        [](const auto& entry)
        {
            return entry.second.active(Engine::getTicks());
        });
    for (auto& control : controls())
    {
        const auto& key = control.key;
        control.setVisible(!(moving && (key.starts_with("piece:") || key.starts_with("piece-gear:"))));
    }
}

ChessPreparationScreen::Control& ChessPreparationScreen::addControl(UiFocusGroup& parent, std::string key, UiRect frame,
    UiAction action, ChessPreparationButtonOptions options)
{
    auto& control = *parent.addChild<Control>(*this);
    control.key = key;
    control.setFrame(frame).setEnabled(options.enabled);
    if (action)
    {
        control.onClick([this, key = std::move(key), action = std::move(action),
            confirm = !options.confirmationLabel.empty(), touch = options.touchConfirmation](UiFlow ui) {
            equipmentPopover_->hide();
            if (confirmation_.confirm(key, confirm || (touch && touchInput_ && !hasKeyboardFocus())))
                return action(ui);
            rebuild();
            return UiTask<>(boost::cobalt::noop{});
        });
    }
    control.options = std::move(options);
    return control;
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
    if (avatarSource && screen.guideStep_ < 0 && screen.replacementIncomingId_ < 0)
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
        if (screen.touchInput_ && (!options.tooltip.empty() || !tooltipRows.empty() || infoCard || equipmentId >= 0))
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
    if (drag.source.kind != AvatarSource::Kind::Bench && benchDropArea_.contains(drag.position))
        return AvatarDrop{AvatarDrop::Kind::Bench, benchDropArea_};
    if (drag.source.kind != AvatarSource::Kind::Lineup && lineupDropArea_.contains(drag.position))
        return AvatarDrop{AvatarDrop::Kind::Lineup, lineupDropArea_};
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
    return std::nullopt;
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
        movePiece(ui, source.id);
        return;
    }
    if (auto action = rosterOrder_.reorder(session_.state(), source.id, drop.slot))
        requestAction(ui, std::move(*action), "出戰順序已更新");
}

void ChessPreparationScreen::drawAvatarDrag()
{
    const auto& drag = *avatarDrag_;
    if (const auto drop = avatarDropAt(drag))
    {
        const auto frame = drop->frame;
        outline(frame, focusLine, Spacing::controlCorner);
    }
    constexpr int size = 60;
    const UiRect frame{
        std::clamp(static_cast<int>(drag.position.x) - size / 2, 0, bounds().w - size),
        std::clamp(static_cast<int>(drag.position.y) - size / 2, 0, bounds().h - size), size, size };
    popupSurface(frame);
    asset("head", drag.source.headId, UiGeometry::inset(frame, 4), true);
}

void ChessPreparationScreen::Control::bindPreview()
{
    auto delay = std::chrono::milliseconds(260);
    if (screen.touchInput_ && !screen.hasKeyboardFocus())
    {
        delay = UiLongPress::delay;
    }
    else if (equipmentId >= 0)
    {
        delay = std::chrono::milliseconds(140);
    }
    onHover([this] { screen.previewControl(key); }, delay);
}

ChessPreparationScreen::Control* ChessPreparationScreen::findControl(const std::string& key) const
{
    for (const auto* group : { controls_, static_cast<UiFocusGroup*>(guide_) })
    {
        for (const auto& child : group->children())
        {
            auto& control = static_cast<Control&>(*child);
            if (control.key == key)
            {
                return &control;
            }
        }
    }
    return nullptr;
}

std::string ChessPreparationScreen::focusKey()
{
    auto* group = focusedChild() == guide_ ? guide_ : controls_;
    auto* focused = group->focusedChild();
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
    }
    touchInput_ = event.source == PointerSource::Touch || GameUtil::isMobileDevice();
    if (!popoverShield_->getVisible() && event.phase == PointerPhase::Wheel && page_.view == View::Piece
        && page_.character.expanded && inspector_.contains(event.uiPosition))
    {
        Widget::activate([this, step = event.wheel.y > 0 ? -1 : 1]
            {
                page_.character.page += step;
                rebuild();
            });
        return PointerResult::Handled;
    }
    return PointerResult::Ignored;
}

void ChessPreparationScreen::clearPointerInteraction()
{
    tooltip_.reset();
    avatarDrag_.reset();
    previewPress_.reset();
    clicks_.reset();
    confirmation_.reset();
}

bool ChessPreparationScreen::onNavigate(UiNavigation navigation)
{
    if (navigation.repeated)
        return true;
    if (page_.view == View::Piece && page_.character.expanded &&
        (navigation.action == UiNavigation::PageUp || navigation.action == UiNavigation::PageDown))
    {
        Widget::activate([this, step = navigation.step()]
            {
                page_.character.page += step;
                rebuild();
            });
        return true;
    }
    return false;
}

void ChessPreparationScreen::dismiss()
{
    if (equipmentPopover_->getVisible())
    {
        dismissEquipmentPopover();
    }
    else if (replacementIncomingId_ >= 0)
    {
        back();
    }
    else if (guideStep_ >= 0)
        finishGuide();
    else if (!confirmation_.armedKey.empty())
    {
        confirmation_.reset();
        rebuild();
    }
    else if (page_.view == View::Piece && !page_.character.expanded)
        complete(0);
    else
        back();
}

void ChessPreparationScreen::pinEquipment(int equipmentId)
{
    tooltip_.reset();
    equipmentPopover_->show(equipmentId, true);
    popoverShield_->setVisible(true);
    equipmentPopover_->body->focus();
}

void ChessPreparationScreen::dismissEquipmentPopover()
{
    tooltip_.reset();
    dismissedPopoverId_ = equipmentPopover_->getVisible() ? equipmentPopover_->equipmentId : -1;
    equipmentPopover_->hide();
    popoverShield_->setVisible(false);
    controls_->focus();
}

void ChessPreparationScreen::clearPreview()
{
    tooltip_.reset();
    if (popoverShield_->getVisible())
    {
        return;
    }
    equipmentPopover_->hide();
    dismissedPopoverId_ = -1;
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
    fill(frame, { 29, 26, 23, static_cast<uint8_t>(246 * opacity) }, 5);
    const Color color{gold.r, gold.g, gold.b, static_cast<uint8_t>(255 * opacity)};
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
    auto rows = control.tooltipRows.empty() ? std::vector<PanelTextSourceRow>{ { .text = control.options.tooltip } } :
                                                    control.tooltipRows;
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

void ChessPreparationScreen::previewControl(const std::string& key)
{
    const bool touch = touchInput_ && !hasKeyboardFocus();
    if (guideStep_ >= 0 || popoverShield_->getVisible() || (avatarDrag_ && avatarDrag_->active)
        || (touch && (!previewPress_.active() || previewPress_.key != key)))
    {
        return;
    }
    tooltip_.reset();
    const auto* control = findControl(key);
    assert(control);
    const int equipmentId = control->equipmentId;
    if (equipmentId != dismissedPopoverId_)
    {
        dismissedPopoverId_ = -1;
    }
    if (equipmentId < 0 || equipmentPopover_->equipmentId != equipmentId)
    {
        equipmentPopover_->hide();
    }
    if ((equipmentId >= 0 && equipmentId == dismissedPopoverId_)
        || (equipmentId < 0 && control->options.tooltip.empty() && control->tooltipRows.empty() && !control->infoCard))
    {
        return;
    }
    if (equipmentId >= 0 && equipmentPopover_->getVisible() && equipmentPopover_->equipmentId == equipmentId)
    {
        return;
    }
    equipmentPopover_->hide();
    if (equipmentId >= 0)
        equipmentPopover_->show(equipmentId);
    else
        showTooltip(*control);
}

void ChessPreparationScreen::drawTopmostOverlay()
{
    drawActionFeedback();
    if (guideStep_ >= 0)
    {
        return;
    }
    if (avatarDrag_ && avatarDrag_->active)
    {
        drawAvatarDrag();
        return;
    }
    const auto& targets = popoverShield_->getVisible() ? equipmentPopover_->targets : glossaryTargets_;
    if (drawChessTermPreview(targets, hoverTarget()) || !tooltip_) return;
    const auto &[frame, layout, card] = *tooltip_;
    if (card)
    {
        drawChessInfoPreview(*card, frame);
        return;
    }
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
