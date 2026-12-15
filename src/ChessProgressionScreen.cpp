#include "ChessProgressionScreen.h"

#include "ChessGlossaryUi.h"
#include "ChessPresentationHelpers.h"
#include "ChessProgressionRules.h"
#include "ChessUiCommon.h"
#include "ChessUiStyle.h"
#include "Engine.h"
#include "Font.h"
#include "PointerInput.h"
#include "UIRenderer.h"
#include "UiControls.h"
#include "UiGeometry.h"
#include "UiRegion.h"

#include <algorithm>
#include <format>
#include <vector>

namespace KysChess
{
std::string progressionEnemyArmedDetail(const ChessProgressionNode& node)
{
    return std::format("敵方 {} 人持械，最高 {} 階{}",
        node.enemyEquipmentCount, node.enemyEquipmentMaxTier, node.enemyDualEquipment ? "，雙裝備" : "");
}

namespace
{

using namespace ChessUiStyle;

void fillRect(UiRect frame, Color color, int radius = 0)
{
    UIRenderer::getInstance()->fillRoundedRect(color, frame.x, frame.y, frame.w, frame.h, radius);
}

void outlineRect(UiRect frame, Color color, int radius = 0)
{
    UIRenderer::getInstance()->drawRoundedRect(color, frame.x, frame.y, frame.w, frame.h, radius);
}

Color themeAccentColor(ChessStageThemeId theme, std::uint8_t alpha = 255)
{
    const auto& info = chessStageThemeInfo(theme);
    return { info.accentR, info.accentG, info.accentB, alpha };
}

class ChessProgressionScreen final : public UiScreen<int>
{
public:
    ChessProgressionScreen(const ChessGameSession& session, int initialNodeId)
        : session_(session)
        , roadmap_(buildChessProgressionRoadmap(session.state(), session.content()))
        , selectedNodeId_(initialNodeId >= 0 && roadmap_.node(initialNodeId) ? initialNodeId : roadmap_.currentNodeId)
    {
        controls_ = addChild<UiFocusGroup>();
        onBack(resultAction(0));
        rebuild();
    }

private:
    struct NodeControl final : UiRegion
    {
        ChessProgressionScreen& screen;
        int nodeId{};
        UIRenderer::Drawing drawing;

        NodeControl(ChessProgressionScreen& owner, int id)
            : screen(owner)
            , nodeId(id)
        {
        }

        void draw() override
        {
            const auto* node = screen.roadmap_.node(nodeId);
            if (!node)
            {
                return;
            }
            const auto frame = bounds();
            const auto state = interaction();
            const bool completed = screen.roadmap_.campaignComplete || node->id < screen.roadmap_.currentNodeId;
            const bool current = !screen.roadmap_.campaignComplete && node->id == screen.roadmap_.currentNodeId;
            const bool selected = node->id == screen.selectedNodeId_;
            Color bg = quietFill;
            if (selected || getState() == NodePress)
            {
                bg = activeFill;
            }
            else if (current)
            {
                bg = { 96, 82, 52, 170 };
            }
            else if (node->isMilestone)
            {
                bg = { 56, 44, 34, 170 };
            }
            else if (completed)
            {
                bg = { 28, 34, 28, 130 };
            }
            fillRect(frame, bg, Spacing::controlCorner);

            const Color accent = current ? progressionCurrentIndicatorColor()
                : node->isFinal ? negative
                : node->isMilestone ? gold
                : completed ? positive
                : themeAccentColor(node->theme, 180);
            fillRect({ frame.x + 1, frame.y + 3, 3, frame.h - 6 }, accent);

            if (current)
            {
                attentionOutline(frame, progressionCurrentIndicatorColor(), 3);
            }
            else if (state.focused)
            {
                outlineRect(frame, focusLine, Spacing::controlCorner);
            }
            else if (selected)
            {
                outlineRect(frame, gold, Spacing::controlCorner);
            }
            else if (node->isMilestone)
            {
                outlineRect(frame, { gold.r, gold.g, gold.b, 120 }, Spacing::controlCorner);
            }
            else
            {
                outlineRect(frame, line, Spacing::controlCorner);
            }

            if (selected)
            {
                fillRect({ frame.x + 6, frame.y + frame.h - 3, frame.w - 12, 2 }, gold);
            }

            UIRenderer::getInstance()->draw(drawing);
        }
    };

    struct BackButton final : UiRegion
    {
        void draw() override
        {
            controlButton(bounds(), "返回", Type::body, interaction(), Icon::Left);
        }
    };

    void selectNode(int id)
    {
        if (selectedNodeId_ == id) return;
        selectedNodeId_ = id;
        nodeControls_[id]->focus();
        rebuildInspector();
    }

    void rebuild()
    {
        controls_->clearChilds();
        nodeControls_.clear();
        nodeFrames_.clear();
        tagBadges_.clear();
        staticContent_ = {};
        inspectorContent_ = {};

        w_ = Engine::getInstance()->getUIWidth();
        h_ = Engine::getInstance()->getUIHeight();

        const UiRect headerRect{ 16, 16, w_ - 32, 52 };
        const UiRect bodyRect{ 16, 80, w_ - 32, h_ - 96 };
        inspectorRect_ = { bodyRect.x + bodyRect.w - 344, bodyRect.y, 344, bodyRect.h };
        graphRect_ = { bodyRect.x, bodyRect.y, bodyRect.w - inspectorRect_.w - 12, bodyRect.h };

        auto* back = controls_->addChild<BackButton>();
        back->setFrame({ 1080, 20, 168, 44 });
        back->onClick(resultAction(0));

        const int actCount = std::max(1, static_cast<int>(roadmap_.acts.size()));
        const UiRect rowsArea = UiGeometry::inset(graphRect_, 12, 10);
        const int rowGap = 6;
        const int rowHeight = std::max(54, (rowsArea.h - rowGap * (actCount - 1)) / actCount);

        nodeFrames_.resize(roadmap_.nodes.size());
        for (int actIdx = 0; actIdx < actCount; ++actIdx)
        {
            const auto& act = roadmap_.acts[static_cast<std::size_t>(actIdx)];
            const UiRect rowRect{
                rowsArea.x,
                rowsArea.y + actIdx * (rowHeight + rowGap),
                rowsArea.w,
                rowHeight,
            };
            const int labelW = 174;
            const UiRect trackRect{
                rowRect.x + labelW + 10,
                rowRect.y + 4,
                rowRect.w - labelW - 16,
                rowRect.h - 8,
            };
            const int count = std::max(1, static_cast<int>(act.nodeIds.size()));
            const int nodeGap = 14;
            const int nodeW = (trackRect.w - nodeGap * (count - 1)) / count;
            for (int col = 0; col < count; ++col)
            {
                const int nodeId = act.nodeIds[static_cast<std::size_t>(col)];
                const auto* node = roadmap_.node(nodeId);
                if (!node)
                {
                    continue;
                }
                // Reserve slight vertical offset for future multi-lane DAG nodes.
                const int laneShift = node->lane * 6;
                const UiRect frame{
                    trackRect.x + col * (nodeW + nodeGap),
                    trackRect.y + laneShift,
                    nodeW,
                    trackRect.h,
                };
                nodeFrames_[static_cast<std::size_t>(nodeId)] = frame;

                auto* ctrl = controls_->addChild<NodeControl>(*this, nodeId);
                ctrl->setFrame(frame);
                const auto select = [this, nodeId] { selectNode(nodeId); };
                ctrl->onHover(select);
                ctrl->onClick(select);
                recordNodeDrawing(*ctrl, *node, frame);
                nodeControls_.push_back(ctrl);
            }
        }

        {
            auto recording = UIRenderer::getInstance()->record(staticContent_);
            fillRect({ 0, 0, w_, h_ }, { 10, 9, 8, 175 });
            const int titleRight = page("江湖賽程圖");
            fillRect(graphRect_, panelFill, Spacing::panelCorner);
            outlineRect(graphRect_, line, Spacing::panelCorner);
            fillRect(inspectorRect_, panelFill, Spacing::panelCorner);
            outlineRect(inspectorRect_, line, Spacing::panelCorner);

            const auto difficulty = chessDifficultyDisplayName(session_.content().difficulty());
            const auto progress = roadmap_.campaignComplete ? std::format("{} · 已通關", difficulty)
                : std::format("{} · 第 {}/{} 關", difficulty, roadmap_.currentNodeId + 1, roadmap_.nodes.size());
            label(progress, Type::metadata, titleRight + 24, 34, ink, 300);

            // Compact restrained icon legend on the right of the header (hoverable for full descriptions).
            struct LegendItem
            {
                const char* label;
                ChessProgressionTagVisual visual;
            };
            const std::array<LegendItem, 6> kLegend{{
                { "裝備", progressionRewardTagVisual(ChessProgressionRewardKind::Equipment) },
                { "天賦裝", progressionRewardTagVisual(ChessProgressionRewardKind::TalentEquipment) },
                { "內功", progressionRewardTagVisual(ChessProgressionRewardKind::Neigong) },
                { "封禁", progressionRewardTagVisual(ChessProgressionRewardKind::ForcedBan) },
                { "神兵", progressionRewardTagVisual(ChessProgressionRewardKind::DivineWeaponShop) },
                { "敵械", progressionEnemyArmedTagVisual() },
            }};
            int lx = back->bounds().x - 12;
            for (auto it = kLegend.rbegin(); it != kLegend.rend(); ++it)
            {
                const int lw = 16 + 6 + Font::getTextDrawSize(it->label) * 7 + 12;
                lx -= lw + 6;
                const UiRect pill{ lx, headerRect.y + 14, lw, 24 };
                fillRect(pill, { 28, 26, 24, 220 }, 4);
                outlineRect(pill, { 148, 138, 124, 120 }, 4);
                asset("chess-preparation", iconId(it->visual.icon), { pill.x + 5, pill.y + 4, 16, 16 }, false, it->visual.tint);
                Font::getInstance()->draw(it->label, 14, pill.x + 25, pill.y + 5, ink);
                tagBadges_.push_back({
                    .frame = pill,
                    .icon = it->visual.icon,
                    .badgeText = it->label,
                    .legendStyle = true,
                    .infoCard = ChessInfoCardContent{
                        .title = it->visual.title,
                        .description = it->visual.summary,
                        .titleColor = it->visual.tint,
                    },
                });
            }

            // Act labels and DAG connector lines.
            for (int actIdx = 0; actIdx < actCount; ++actIdx)
            {
                const auto& act = roadmap_.acts[static_cast<std::size_t>(actIdx)];
                const UiRect rowRect{
                    rowsArea.x,
                    rowsArea.y + actIdx * (rowHeight + rowGap),
                    rowsArea.w,
                    rowHeight,
                };
                const bool isCurrentAct = !roadmap_.campaignComplete && roadmap_.currentAct()
                    && roadmap_.currentAct()->actIndex == actIdx;
                UIRenderer::getInstance()->pushClip(rowRect);
                asset("chess-stage-strips", static_cast<int>(act.theme), rowRect, false);
                UIRenderer::getInstance()->popClip();
                fillRect(rowRect, isCurrentAct ? Color{ 38, 32, 24, 96 } : Color{ 16, 15, 14, 128 }, 4);
                if (isCurrentAct)
                {
                    outlineRect(rowRect, { gold.r, gold.g, gold.b, 130 }, 4);
                }
                fillRect({ rowRect.x + 2, rowRect.y + 6, 4, rowRect.h - 12 }, themeAccentColor(act.theme), 2);
                label(act.title, 16, rowRect.x + 14, rowRect.y + (rowRect.h > 64 ? 13 : 9),
                    isCurrentAct ? gold : ink, 162);
                label(act.venueName, 14, rowRect.x + 14, rowRect.y + (rowRect.h > 64 ? 36 : 30),
                    themeAccentColor(act.theme), 162);
            }

            // Draw directed connectors for all DAG edges (within-act and cross-act row transitions).
            for (const auto& node : roadmap_.nodes)
            {
                const auto& from = nodeFrames_[static_cast<std::size_t>(node.id)];
                for (const int nextId : node.nextNodeIds)
                {
                    const auto* target = roadmap_.node(nextId);
                    if (!target)
                    {
                        continue;
                    }
                    const auto& to = nodeFrames_[static_cast<std::size_t>(nextId)];
                    const bool traversed = roadmap_.campaignComplete || nextId <= roadmap_.currentNodeId;
                    const Color edgeColor = traversed ? Color{ positive.r, positive.g, positive.b, 170 }
                        : Color{ gold.r, gold.g, gold.b, 95 };
                    if (target->actIndex == node.actIndex)
                    {
                        const int x1 = from.x + from.w;
                        const int y1 = from.y + from.h / 2;
                        const int x2 = to.x;
                        const int y2 = to.y + to.h / 2;
                        const int midX = (x1 + x2) / 2;
                        fillRect({ x1, y1 - 1, std::max(1, midX - x1), 2 }, edgeColor);
                        if (y1 != y2)
                        {
                            fillRect({ midX - 1, std::min(y1, y2), 2, std::abs(y2 - y1) + 2 }, edgeColor);
                        }
                        fillRect({ midX, y2 - 1, std::max(1, x2 - midX), 2 }, edgeColor);
                    }
                    else
                    {
                        // Subtle stepped wrap-around connector bridging Act N's last node to Act N+1's first node.
                        const int startX = from.x + from.w;
                        const int startY = from.y + from.h / 2;
                        const int railX = std::min(graphRect_.x + graphRect_.w - 6, startX + 8);
                        const int gutterY = (from.y + from.h + to.y) / 2;
                        const int entryX = to.x - 6;
                        const int endY = to.y + to.h / 2;
                        const Color crossColor = traversed ? Color{ positive.r, positive.g, positive.b, 130 }
                            : Color{ gold.r, gold.g, gold.b, 75 };
                        fillRect({ startX, startY - 1, std::max(1, railX - startX), 2 }, crossColor);
                        fillRect({ railX - 1, startY, 2, std::max(1, gutterY - startY + 1) }, crossColor);
                        fillRect({ entryX, gutterY - 1, std::max(1, railX - entryX), 2 }, crossColor);
                        fillRect({ entryX, gutterY, 2, std::max(1, endY - gutterY + 1) }, crossColor);
                        fillRect({ entryX, endY - 1, std::max(1, to.x - entryX), 2 }, crossColor);
                    }
                }
            }
        }

        rebuildInspector();
        controls_->focus();
        if (selectedNodeId_ >= 0 && selectedNodeId_ < static_cast<int>(nodeControls_.size()))
        {
            nodeControls_[static_cast<std::size_t>(selectedNodeId_)]->focus();
        }
    }

    void recordNodeDrawing(NodeControl& ctrl, const ChessProgressionNode& node, UiRect frame)
    {
        auto recording = UIRenderer::getInstance()->record(ctrl.drawing);
        const bool completed = roadmap_.campaignComplete || node.id < roadmap_.currentNodeId;
        const bool current = !roadmap_.campaignComplete && node.id == roadmap_.currentNodeId;

        const Color titleColor = current ? gold : completed ? positive : ink;
        const std::string title = std::format("第 {} 關", node.fightNumber);
        Font::getInstance()->draw(title, 16, frame.x + 10, frame.y + 6, titleColor);

        if (node.isMilestone || node.isFinal)
        {
            label(node.isFinal ? "決戰" : "關隘", 14, frame.x + frame.w - 36, frame.y + 7,
                node.isFinal ? negative : gold, 30);
        }

        // Bottom row: restrained icon badges with per-icon hover tooltips.
        constexpr Color tagBg{ 26, 24, 22, 215 };
        constexpr Color tagBorder{ 148, 138, 124, 125 };
        int px = frame.x + 10;
        const int py = frame.y + frame.h - 25;
        const int maxX = frame.x + frame.w - 6;
        auto drawIconBadge = [&](const ChessProgressionTagVisual& vis, const std::string& detailText)
        {
            const int iconSz = 16;
            const int pw = iconSz + 6;
            if (px + pw > maxX)
            {
                return;
            }
            const UiRect badge{ px, py, pw, 22 };
            fillRect(badge, tagBg, 3);
            outlineRect(badge, tagBorder, 3);
            asset("chess-preparation", iconId(vis.icon), { badge.x + 3, badge.y + 3, iconSz, iconSz }, false, vis.tint);
            tagBadges_.push_back({
                .frame = badge,
                .icon = vis.icon,
                .legendStyle = false,
                .infoCard = ChessInfoCardContent{
                    .title = vis.title,
                    .description = detailText.empty() ? std::string(vis.summary) : detailText,
                    .titleColor = vis.tint,
                },
            });
            px += pw + 4;
        };

        for (const auto& reward : node.rewards)
        {
            drawIconBadge(progressionRewardTagVisual(reward.kind), reward.detail);
        }
        if (node.enemyEquipmentCount > 0)
        {
            drawIconBadge(progressionEnemyArmedTagVisual(), progressionEnemyArmedDetail(node));
        }
    }

    void rebuildInspector()
    {
        inspectorContent_ = {};
        const auto* node = roadmap_.node(selectedNodeId_);
        assert(node);
        const auto& act = roadmap_.acts[static_cast<std::size_t>(node->actIndex)];
        const bool current = !roadmap_.campaignComplete && node->id == roadmap_.currentNodeId;

        auto recording = UIRenderer::getInstance()->record(inspectorContent_);
        const int x = inspectorRect_.x + 18;
        const int innerW = inspectorRect_.w - 36;
        int y = inspectorRect_.y + 18;

        // Node heading.
        const std::string heading = node->isFinal
            ? std::format("第 {} 關 · 終局決戰", node->fightNumber)
            : node->isMilestone
                ? std::format("第 {} 關 · 關隘試煉", node->fightNumber)
                : std::format("第 {} 關", node->fightNumber);
        Font::getInstance()->draw(heading, Type::sectionTitle, x, y,
            node->isFinal ? negative : node->isMilestone ? gold : ink);
        y += 30;

        const UiRect venueCard{ x, y, innerW, 64 };
        asset("chess-stage-strips", static_cast<int>(node->theme), venueCard, false);
        fillRect(venueCard, { 24, 21, 18, 135 }, 4);
        label(act.title, Type::body, x + 14, y + 9, themeAccentColor(node->theme), innerW - 28);
        label(act.venueName, Type::metadata, x + 14, y + 35, ink, innerW - 28);
        y += venueCard.h + 20;

        auto section = [&](const std::string& title)
        {
            label(title, Type::body, x, y, gold, innerW);
            fillRect({ x, y + 26, innerW, 1 }, line);
            y += 38;
        };
        auto entry = [&](Icon icon, Color tint, const std::string& text)
        {
            constexpr int size = 22;
            constexpr int indent = size + 10;
            asset("chess-preparation", iconId(icon), { x, y, size, size }, false, tint);
            label(text, Type::metadata, x + indent, y + 3, ink, innerW - indent, 2);
            y += displayTextAdvance(text, Type::metadata) > innerW - indent ? 48 : 34;
        };
        section("敵軍預告");
        const auto range = [](int low, int high)
        {
            return low == high ? std::to_string(low) : std::format("{}–{}", low, high);
        };
        entry(Icon::Character, negative, std::format("{} 名 · {} 星 · {} 費", node->enemyCount,
            range(node->enemyMinStar, node->enemyMaxStar), range(node->enemyMinTier, node->enemyMaxTier)));
        if (node->noEnemySynergy)
            entry(Icon::Link, positive, session_.content().difficulty() == Difficulty::Easy
                ? "獨立抽取棋子" : "優先選擇低羈絆陣容");
        if (node->enemyEquipmentCount > 0)
        {
            const auto visual = progressionEnemyArmedTagVisual();
            entry(visual.icon, visual.tint, progressionEnemyArmedDetail(*node));
        }

        y += 10;
        section("通關收益與事件");
        auto bounty = std::format("賞金 +{} 金", node->baseGold);
        if (current)
            bounty += std::format(" · 預估利息 +{} 金", ChessProgressionRules::interestGold(session_.state(), session_.content()));
        entry(Icon::Coin, gold, bounty);
        entry(Icon::Cultivation, positive, std::format("經驗 +{}", node->experience));
        for (const auto& reward : node->rewards)
        {
            const auto visual = progressionRewardTagVisual(reward.kind);
            entry(visual.icon, visual.tint, reward.detail);
        }
        if (node->isFinal)
            entry(Icon::Expedition, context, "通關後可繼續挑戰遠征");
    }

    void draw() override
    {
        UIRenderer::getInstance()->draw(staticContent_);
        UIRenderer::getInstance()->draw(inspectorContent_);
    }

    void drawTopmostOverlay() override
    {
        if (!isInputOwner() || usesKeyboardFocus()) return;
        auto& pointer = PointerInput::instance();
        if (!pointer.hasMouseHover()) return;
        const auto pos = pointer.logicalPointerUiPosition();
        for (const auto& tag : tagBadges_)
        {
            if (!tag.frame.contains(pos)) continue;
            const int radius = tag.legendStyle ? 4 : 3;
            fillRect(tag.frame, activeFill, radius);
            outlineRect(tag.frame, gold, radius);
            if (tag.legendStyle)
            {
                asset("chess-preparation", iconId(tag.icon), { tag.frame.x + 5, tag.frame.y + 4, 16, 16 }, false, gold);
                Font::getInstance()->draw(tag.badgeText, 14, tag.frame.x + 25, tag.frame.y + 5, gold);
            }
            else
            {
                asset("chess-preparation", iconId(tag.icon), { tag.frame.x + 3, tag.frame.y + 3, 16, 16 }, false, gold);
            }
            drawChessInfoPreview(tag.infoCard, tag.frame);
            return;
        }
    }

    struct TagBadge
    {
        UiRect frame;
        Icon icon;
        std::string badgeText;
        bool legendStyle{};
        ChessInfoCardContent infoCard;
    };

    const ChessGameSession& session_;
    ChessProgressionRoadmap roadmap_;
    UiFocusGroup* controls_{};
    std::vector<NodeControl*> nodeControls_;
    std::vector<UiRect> nodeFrames_;
    std::vector<TagBadge> tagBadges_;
    UiRect graphRect_{};
    UiRect inspectorRect_{};
    UIRenderer::Drawing staticContent_;
    UIRenderer::Drawing inspectorContent_;
    int selectedNodeId_{};
};

}    // namespace

UiTask<void> showChessProgressionScreen(
    UiFlow& ui,
    const ChessGameSession& session,
    int initialNodeId)
{
    ChessProgressionScreen screen(session, initialNodeId);
    co_await ui.run(screen);
}

}    // namespace KysChess
