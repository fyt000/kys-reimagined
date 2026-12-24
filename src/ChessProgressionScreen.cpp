#include "ChessProgressionScreen.h"

#include "ChessGlossaryUi.h"
#include "UiFlow.h"
#include "ChessGameSession.h"
#include "ChessPresentationHelpers.h"
#include "ChessProgressionPlan.h"
#include "ChessProgressionRules.h"
#include "ChessUiCommon.h"
#include "ChessUiStyle.h"
#include "Engine.h"
#include "Font.h"
#include "PointerInput.h"
#include "UIRenderer.h"
#include "Button.h"
#include "UiGeometry.h"
#include "UiRegion.h"

#include <algorithm>
#include <format>
#include <vector>

namespace KysChess
{
Color progressionThemeAccent(ChessStageThemeId theme, std::uint8_t alpha)
{
    const auto& info = chessStageThemeInfo(theme);
    return { info.accentR, info.accentG, info.accentB, alpha };
}

void drawProgressionStageStrip(ChessStageThemeId theme, UiRect frame)
{
    UIRenderer::getInstance()->pushClip(frame);
    ChessUiStyle::asset("chess-stage-strips", static_cast<int>(theme), frame, false);
    UIRenderer::getInstance()->popClip();
}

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

constexpr Color currentStage{118, 216, 255, 255};

struct StageTag
{
    Icon icon;
    Color tint;
    const char* label;
    const char* title;
    const char* summary;
};

constexpr StageTag equipment{Icon::Bag, ink, "裝備", "裝備獎勵", "過關後可自選一件裝備"};
constexpr StageTag talentEquipment{Icon::Spark, gold, "天賦裝", "天賦裝備", "觸發天賦專屬的額外裝備獎勵"};
constexpr StageTag neigong{Icon::Book, positive, "內功", "內功獎勵", "過關後可習得一門內功心法"};
constexpr StageTag ban{Icon::Ban, exclusive, "封禁", "封禁解鎖", "過關後增加可封禁的名額"};
constexpr StageTag shop{Icon::Sword, gold, "神兵", "神兵商店", "過關後開放傳說裝備選購"};
constexpr StageTag protagonistPromotion{Icon::Up, gold, "升星", "小蝦米升星", "通過第 3 關後小蝦米自動升至二星，並解鎖普攻習藝羈絆"};
constexpr StageTag armed{Icon::Armor, negative, "敵械", "敵方持械", "本關敵方棋子攜帶裝備出戰"};

StageTag rewardVisual(ChessProgressionRewardKind kind)
{
    using enum ChessProgressionRewardKind;
    switch (kind)
    {
    case Equipment: return equipment;
    case TalentEquipment: return talentEquipment;
    case Neigong: return neigong;
    case ForcedBan: return ban;
    case DivineWeaponShop: return shop;
    case ProtagonistPromotion: return protagonistPromotion;
    }
    std::unreachable();
}

} // namespace

ChessProgressionTagVisual progressionRewardTagVisual(ChessProgressionRewardKind kind)
{
    const auto visual = rewardVisual(kind);
    return { visual.icon, visual.tint };
}

ChessProgressionTagVisual progressionEnemyArmedTagVisual()
{
    return { armed.icon, armed.tint };
}

namespace
{

class ChessProgressionScreen final : public UiScreen<>
{
    struct NodeControl final : UiRegion
    {
        NodeControl(ChessProgressionScreen& owner, const ChessProgressionNode& node, UiRect frame) :
            UiRegion(frame), screen(owner), node(node)
        {
            auto select = [this] {
                focus();
                if (std::exchange(screen.selected_, &this->node) != &this->node) screen.rebuildInspector();
            };
            onHover(select);
            onClick(select);
        }

        ChessProgressionScreen& screen;
        const ChessProgressionNode& node;
        UIRenderer::Drawing drawing;

        void draw() override
        {
            const auto frame = bounds();
            const auto state = interaction();
            const auto& map = screen.roadmap_;
            const bool current = !map.campaignComplete && node.id == map.currentNodeId;
            const bool completed = map.campaignComplete || node.id < map.currentNodeId;
            const bool selected = &node == screen.selected_;
            const Color bg = selected || state.hovered ? activeFill
                : current ? Color{96, 82, 52, 170}
                : node.isMilestone ? Color{56, 44, 34, 170}
                : completed ? Color{28, 34, 28, 130} : quietFill;
            const Color accent = current ? currentStage : node.isFinal ? negative
                : node.isMilestone ? gold : completed ? positive : progressionThemeAccent(node.theme, 180);
            fillRect(frame, bg, Spacing::controlCorner);
            fillRect({frame.x + 1, frame.y + 3, 3, frame.h - 6}, accent);
            if (current) attentionOutline(frame, currentStage, 3);
            else
            {
                const Color border = state.focused ? focusLine : selected ? gold
                    : node.isMilestone ? Color{gold.r, gold.g, gold.b, 120} : line;
                outlineRect(frame, border, Spacing::controlCorner);
            }
            if (selected) fillRect({frame.x + 6, frame.y + frame.h - 3, frame.w - 12, 2}, gold);
            UIRenderer::getInstance()->draw(drawing);
        }
    };

public:
    explicit ChessProgressionScreen(const ChessGameSession& session) : session_(session),
        roadmap_(buildChessProgressionRoadmap(session.state(), session.content())), selected_(roadmap_.currentNode())
    {
        setFocusNavigation(UiFocusDirection::Spatial);
        onBack(resultAction());
        const UiRect back{1080, 20, 168, 44};
        addChild<Button>("返回", back, Type::body, false, Icon::Left)->onClick(backAction());
        auto* engine = Engine::getInstance();
        const UiRect canvas{0, 0, engine->getUIWidth(), engine->getUIHeight()};
        auto graph = UiGeometry::inset(canvas, 16);
        UiGeometry::takeTop(graph, 64);
        inspectorRect_ = UiGeometry::takeRight(graph, 344, 12);

        auto recording = UIRenderer::getInstance()->record(staticContent_);
        fillRect(canvas, {10, 9, 8, 175});
        const int titleRight = page("江湖賽程圖");
        for (auto area : {graph, inspectorRect_})
        {
            fillRect(area, panelFill, Spacing::panelCorner);
            outlineRect(area, line, Spacing::panelCorner);
        }
        const auto difficulty = chessDifficultyDisplayName(session_.content().difficulty());
        const auto progress = roadmap_.campaignComplete ? std::format("{} · 已通關", difficulty)
            : std::format("{} · 第 {}/{} 關", difficulty, roadmap_.currentNodeId + 1, roadmap_.nodes.size());
        label(progress, Type::metadata, titleRight + 24, 34, ink, 300);
        int right = back.x - 12;
        const auto fifthTag = session_.state().talent == ChessTalentId::Protagonist ? protagonistPromotion : shop;
        for (const auto& tag : {armed, fifthTag, ban, neigong, talentEquipment, equipment})
        {
            const int width = 34 + Font::getTextDrawSize(tag.label) * 7;
            right -= width + 6;
            addBadge({right, 30, width, 24}, tag, tag.label);
        }
        const auto rows = UiGeometry::inset(graph, 12, 10);
        const int count = int(roadmap_.acts.size());
        const int height = std::max(54, (rows.h + 6) / count - 6);
        std::vector<UiRect> frames(roadmap_.nodes.size());
        for (const auto& act : roadmap_.acts)
        {
            const UiRect row{rows.x, rows.y + act.actIndex * (height + 6), rows.w, height};
            drawAct(act, row);
            const UiRect track{row.x + 184, row.y + 4, row.w - 190, row.h - 8};
            const int columns = int(act.nodeIds.size());
            for (int i = 0; i < columns; ++i)
            {
                const auto& node = roadmap_.nodes[act.nodeIds[i]];
                auto& frame = frames[node.id];
                frame = UiGeometry::gridCell(track, i, columns, 1, {14, 0});
                frame.y += node.lane * 6;
                auto* control = addChild<NodeControl>(*this, node, frame);
                if (&node == selected_) control->focus();
                recordNodeDrawing(*control, node, frame);
            }
        }
        drawConnectors(frames, graph.x + graph.w - 6);
        rebuildInspector();
    }

private:
    void drawAct(const ChessProgressionAct& act, UiRect row)
    {
        const bool current = !roadmap_.campaignComplete && &act == roadmap_.currentAct();
        drawProgressionStageStrip(act.theme, row);
        fillRect(row, current ? Color{38, 32, 24, 96} : Color{16, 15, 14, 128}, 4);
        if (current) outlineRect(row, {gold.r, gold.g, gold.b, 130}, 4);
        fillRect({row.x + 2, row.y + 6, 4, row.h - 12}, progressionThemeAccent(act.theme), 2);
        label(act.title, 16, row.x + 14, row.y + (row.h > 64 ? 13 : 9), current ? gold : ink, 162);
        label(act.venueName, 14, row.x + 14, row.y + (row.h > 64 ? 36 : 30), progressionThemeAccent(act.theme), 162);
    }

    void drawConnectors(const std::vector<UiRect>& frames, int right)
    {
        for (const auto& node : roadmap_.nodes)
        {
            const auto& from = frames[node.id];
            for (int next : node.nextNodeIds)
            {
                const auto& to = frames[next];
                const int x = from.x + from.w, y = from.y + from.h / 2, end = to.y + to.h / 2;
                const bool sameAct = roadmap_.nodes[next].actIndex == node.actIndex;
                const bool traversed = roadmap_.campaignComplete || next <= roadmap_.currentNodeId;
                Color edge = traversed ? positive : gold;
                edge.a = sameAct ? (traversed ? 170 : 95) : (traversed ? 130 : 75);
                if (sameAct)
                {
                    const int mid = (x + to.x) / 2;
                    fillRect({x, y - 1, mid - x, 2}, edge);
                    if (y != end) fillRect({mid - 1, std::min(y, end), 2, std::abs(end - y) + 2}, edge);
                    fillRect({mid, end - 1, to.x - mid, 2}, edge);
                }
                else
                {
                    const int rail = std::min(right, x + 8), gutter = (from.y + from.h + to.y) / 2;
                    fillRect({x, y - 1, rail - x, 2}, edge);
                    fillRect({rail - 1, y, 2, gutter - y + 1}, edge);
                    fillRect({to.x - 6, gutter - 1, rail - to.x + 6, 2}, edge);
                    fillRect({to.x - 6, gutter, 2, end - gutter + 1}, edge);
                    fillRect({to.x - 6, end - 1, 6, 2}, edge);
                }
            }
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

        const int py = frame.y + frame.h - 25;
        int px = frame.x + 10;
        auto badge = [&](const StageTag& tag, const std::string& detail) {
            if (px + 22 > frame.x + frame.w - 6) return;
            addBadge({px, py, 22, 22}, tag, {}, detail);
            px += 26;
        };
        for (const auto& reward : node.rewards) badge(rewardVisual(reward.kind), reward.detail);
        if (node.enemyEquipmentCount > 0) badge(armed, progressionEnemyArmedDetail(node));
    }

    struct Badge
    {
        UiRect frame;
        Icon icon;
        std::string text;
        ChessInfoCardContent info;

        void draw(bool hovered) const
        {
            const bool legend = !text.empty();
            const auto [x, y, w, h] = frame;
            const auto bg = legend ? Color{28, 26, 24, 220} : Color{26, 24, 22, 215};
            const auto border = legend ? Color{148, 138, 124, 120} : Color{148, 138, 124, 125};
            fillRect(frame, hovered ? activeFill : bg, legend ? 4 : 3);
            outlineRect(frame, hovered ? gold : border, legend ? 4 : 3);
            asset("chess-preparation", iconId(icon), {x + (legend ? 5 : 3), y + (legend ? 4 : 3), 16, 16},
                false, hovered ? gold : info.titleColor);
            if (legend) Font::getInstance()->draw(text, 14, x + 25, y + 5, hovered ? gold : ink);
        }
    };

    void addBadge(UiRect frame, const StageTag& tag, const std::string& text, const std::string& detail = {})
    {
        badges_.push_back({frame, tag.icon, text, {tag.title, detail.empty() ? tag.summary : detail, tag.tint}});
        badges_.back().draw(false);
    }

    void rebuildInspector()
    {
        inspectorContent_ = {};
        const auto* node = selected_;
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
        label(act.title, Type::body, x + 14, y + 9, progressionThemeAccent(node->theme), innerW - 28);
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
            entry(armed.icon, armed.tint, progressionEnemyArmedDetail(*node));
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
            const auto visual = rewardVisual(reward.kind);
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
        if (usesKeyboardFocus()) return;
        const auto& pointer = PointerInput::instance();
        if (!pointer.hasMouseHover()) return;
        for (const auto& badge : badges_)
        {
            if (!badge.frame.contains(pointer.logicalPointerUiPosition())) continue;
            badge.draw(true);
            drawChessInfoPreview(badge.info, badge.frame);
            return;
        }
    }

    const ChessGameSession& session_;
    const ChessProgressionRoadmap roadmap_;
    const ChessProgressionNode* selected_;
    std::vector<Badge> badges_;
    UiRect inspectorRect_{};
    UIRenderer::Drawing staticContent_, inspectorContent_;
};
}

UiTask<> showChessProgressionScreen(UiFlow& ui, const ChessGameSession& session)
{
    ChessProgressionScreen screen(session);
    co_await ui.run(screen);
}
} // namespace KysChess
