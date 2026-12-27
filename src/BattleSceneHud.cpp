#include "BattleSceneHud.h"
#include "battle/BattleRuntimeSession.h"
#include "battle/BattleStatusSystem.h"

#include "BattleSceneControls.h"
#include "BattleScenePauseControl.h"
#include "BattleSceneRenderMath.h"
#include "BattleSceneUnitStore.h"
#include "ChessBattleTerms.h"
#include "ChessUiStyle.h"
#include "Font.h"
#include "PointerInput.h"
#include "UIRenderer.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <format>
#include <ranges>
#include <string>

namespace
{
using BattleSceneRenderMath::StatusBarHeight;
using BattleSceneRenderMath::BarLayer;
using BattleSceneRenderMath::StatusBarWidth;

void appendStatusBar(
    const KysChess::Battle::BattleRuntimeUnit& unit,
    const BattleSceneUnitPresentationState& presentation,
    UiRect hp, BarLayer layer, bool inspected, float opacity,
    const KysChess::Battle::BattleRuntimeSession* session, Rect source, UiSize canvas,
    std::vector<BattleScenePieceHitTarget>& hits,
    std::vector<Engine::SquareTextureDraw>& draws)
{
    using namespace BattleSceneRenderMath;
    const int barLeft = hp.x;
    const int hpBarY = hp.y;
    const int extraBarY = hpBarY + ActionOffset;
    constexpr Color darkBorder{18, 16, 15, 255};

    const auto scaleAlpha = [&](std::uint8_t alpha) -> std::uint8_t
    {
        return static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(alpha * opacity)), 0, 255));
    };
    const auto addRectangle = [&](Rect rect, Color color, std::uint8_t alpha)
    {
        if (rect.w <= 0 || rect.h <= 0) return;
        color.a = scaleAlpha(alpha);
        draws.push_back({rect, color});
    };
    const auto addOutline = [&](int bar_x, int bar_y, int width, int height, Color color, std::uint8_t alpha)
    {
        addRectangle({bar_x - 1, bar_y - 1, width + 2, 1}, color, alpha);
        addRectangle({bar_x - 1, bar_y + height, width + 2, 1}, color, alpha);
        addRectangle({bar_x - 1, bar_y, 1, height}, color, alpha);
        addRectangle({bar_x + width, bar_y, 1, height}, color, alpha);
    };

    const auto renderBar = [&](int y, int height, int value, int maximum, Color fill,
        std::uint8_t backingAlpha, std::uint8_t fillAlpha, bool bordered)
    {
        if (maximum <= 0) return 0;
        const int filled = statusBarFillWidth(value, maximum);
        addRectangle({barLeft, y, StatusBarWidth, height}, KysChess::ChessUiStyle::panelFill, backingAlpha);
        if (bordered) addOutline(barLeft, y, StatusBarWidth, height, darkBorder, 195);
        addRectangle({barLeft, y, filled, height}, fill, fillAlpha);
        hits.push_back({unit.id, barHitBounds({barLeft, y, StatusBarWidth, height}, source, canvas)});
        return filled;
    };

    if (unit.feignedDeathFrames > 0)
    {
        if (layer != BarLayer::Action) return;
        assert(session);
        const auto& recovery = session->runtime().units.require(unit.id).damage.feignedDeath;
        assert(recovery && recovery->config.delayFrames > 0);
        renderBar(extraBarY, RecoveryBarHeight, unit.feignedDeathFrames, recovery->config.delayFrames,
            KysChess::ChessUiStyle::ink, 160, 255, true);
        return;
    }

    if (layer == BarLayer::Action)
    {
        const bool controlled = session && session->runtime().units.require(unit.id).controlled();
        // The runtime clears cooldownMax when ready, including before the first attack.
        const int maximum = std::max(1, unit.animation.cooldownMax);
        const Color fill = controlled ? Color{145, 156, 168, 255} : Color{228, 179, 103, 255};
        const std::uint8_t fillAlpha = controlled ? 225 : (inspected ? 245 : 205);
        renderBar(extraBarY, CooldownBarHeight, maximum - unit.animation.cooldown,
            maximum, fill, 105, fillAlpha, false);
        return;
    }
    if (layer == BarLayer::Pause)
    {
        if (session && session->runtime().units.require(unit.id).controlled())
        {
            // Drawn after all Mana bars and before all Health bars so neither this unit's
            // nor an overlapping fighter's Mana bar can clip the centered pause glyph.
            const int cx = barLeft + StatusBarWidth / 2 - 4;
            addRectangle({cx, extraBarY - 1, 8, 6}, darkBorder, 225);
            for (int stroke : {cx + 1, cx + 5})
                addRectangle({stroke, extraBarY, 2, 4}, KysChess::ChessUiStyle::ink, 255);
        }
        return;
    }
    if (layer == BarLayer::Mana)
    {
        const int mpY = hpBarY + ManaOffset;
        const bool mpBlocked = session && session->runtime().units.require(unit.id).mpBlocked();
        if (mpBlocked)
        {
            renderBar(mpY, ManaBarHeight, unit.vitals.mp, unit.vitals.maxMp,
                {112, 118, 128, 255}, 115, 235, false);
            if (unit.vitals.maxMp > 0)
            {
                for (int x = barLeft + 1; x < barLeft + StatusBarWidth; x += 4)
                    addRectangle({x, mpY, 1, ManaBarHeight}, darkBorder, 150);
            }
            return;
        }
        const bool mpFull = unit.vitals.maxMp > 0 && unit.vitals.mp >= unit.vitals.maxMp;
        const Color fill = mpFull ? Color{118, 190, 255, 255} : KysChess::ChessUiStyle::mana;
        const int filled = renderBar(mpY, ManaBarHeight, unit.vitals.mp, unit.vitals.maxMp, fill, 115, 255, false);
        if (mpFull && filled > 0 && presentation.mpFullFlashFrames > 0)
        {
            const float progress = static_cast<float>(presentation.mpFullFlashFrames)
                / static_cast<float>(BattleSceneUnitPresentationState::MpFullFlashFrames);
            addRectangle({barLeft, mpY, filled, ManaBarHeight}, {255, 252, 240, 255},
                static_cast<std::uint8_t>(std::lround(180.0f * progress)));
        }
        return;
    }

    const Color teamColor = unit.team == 1 ? KysChess::ChessUiStyle::enemyHealth : KysChess::ChessUiStyle::allyHealth;

    if (session && unit.vitals.hp > 0)
    {
        for (const auto& bound : session->runtime().effectRules.rules())
        {
            if (bound.binding.ownerUnitId != unit.id
                || bound.rule().observation != KysChess::EffectObservationScope::ComboMemberEventSource)
                continue;
            const int count = bound.runtime.eligibleEventCount % bound.rule().everyNthEvent;
            if (count == 0) break;
            const int spacing = StatusBarWidth / bound.rule().everyNthEvent;
            for (int star = 0; star < bound.rule().everyNthEvent; ++star)
            {
                addRectangle({barLeft + star * spacing, hpBarY - 3, 3, 2},
                    star < count ? Color{255, 225, 130, 255} : Color{75, 75, 90, 255}, 255);
            }
            break;
        }
    }

    if (unit.vitals.maxHp <= 0) return;
    addRectangle({barLeft, hpBarY, StatusBarWidth, StatusBarHeight}, KysChess::ChessUiStyle::panelFill, 160);
    hits.push_back({unit.id, barHitBounds({barLeft, hpBarY, StatusBarWidth, StatusBarHeight}, source, canvas)});
    const int hpFillWidth = statusBarFillWidth(unit.vitals.hp, unit.vitals.maxHp);

    if (presentation.hpTrail > static_cast<float>(unit.vitals.hp))
    {
        const int trailHp = static_cast<int>(std::lround(presentation.hpTrail));
        const int trailWidth = statusBarFillWidth(trailHp, unit.vitals.maxHp);
        if (trailWidth > hpFillWidth)
        {
            addRectangle({barLeft + hpFillWidth, hpBarY, trailWidth - hpFillWidth, StatusBarHeight},
                {255, 248, 228, 255}, 225);
        }
    }

    addRectangle({barLeft, hpBarY, hpFillWidth, StatusBarHeight}, teamColor, 255);

    bool hasDamageProtection = false;
    Color protectionColor{};
    if (hpFillWidth > 0)
    {
        if (unit.shield > 0)
        {
            const int shieldWidth = statusBarFillWidth(unit.shield, unit.vitals.maxHp);
            const int visibleShieldWidth = std::min(shieldWidth, hpFillWidth);
            addRectangle({barLeft, hpBarY, visibleShieldWidth, StatusBarHeight}, {250, 200, 0, 255}, 255);
        }

        if (session)
        {
            // Project tick-by-tick net HP loss after shield absorption so shielded units do not show
            // false HP loss, while shield-breaking DoTs stay visible even under a full overlay shield.
            const auto& record = session->runtime().units.require(unit.id);
            const auto dot = KysChess::Battle::previewDamageOverTimeHpLoss(
                record, KysChess::BattleTerms::battleTicksPerSecond);
            int cursorRight = barLeft + hpFillWidth;
            const auto drawDotSegment = [&](int damage, Color baseColor, Color ribColor)
            {
                if (damage <= 0 || cursorRight <= barLeft) return;
                const int width = std::min(cursorRight - barLeft, statusBarFillWidth(damage, unit.vitals.maxHp));
                const int startX = cursorRight - width;
                addRectangle({startX, hpBarY, width, StatusBarHeight}, baseColor, 255);
                for (int x = startX + 1; x < cursorRight; x += 3)
                    addRectangle({x, hpBarY, 1, StatusBarHeight}, ribColor, 115);
                cursorRight = startX;
            };
            drawDotSegment(dot.poisonHpLoss, {34, 152, 68, 255}, {14, 24, 16, 255});
            drawDotSegment(dot.bleedHpLoss, {156, 28, 38, 255}, {28, 10, 12, 255});
        }

        const bool hasDamageBlocks = [&]()
        {
            if (!session)
            {
                return false;
            }
            const auto& record = session->runtime().units.require(unit.id);
            return record.damage.dualWieldBlocksRemaining > 0
                || std::ranges::any_of(record.status.statuses, [](const auto& status)
                {
                    return status.kind == KysChess::BattleStatusKind::DamageBlockLayer && status.stacks > 0;
                });
        }();
        hasDamageProtection = unit.invincible > 0 || hasDamageBlocks;
        if (hasDamageProtection)
        {
            protectionColor = hasDamageBlocks
                ? Color{ 135, 215, 255, 255 }
                : Color{ 255, 170, 95, 255 };
        }
    }

    if (hasDamageProtection)
    {
        addOutline(barLeft, hpBarY, StatusBarWidth, StatusBarHeight, protectionColor, 255);
        if (inspected)
        {
            // Keep the protection outline intact, with ivory end caps for the selected fighter.
            for (int x : {barLeft - 3, barLeft + StatusBarWidth + 1})
                addRectangle({x, hpBarY - 1, 2, StatusBarHeight + 2}, KysChess::ChessUiStyle::ink, 255);
        }
    }
    else if (inspected)
    {
        addOutline(barLeft, hpBarY, StatusBarWidth, StatusBarHeight, KysChess::ChessUiStyle::ink, 255);
    }
    else
    {
        addOutline(barLeft, hpBarY, StatusBarWidth, StatusBarHeight, darkBorder, 195);
    }
}
}    // namespace

namespace BattleSceneHud
{
void collectRoleStatusBars(
    std::span<BattleSceneRenderMath::RoleBarAnchor> anchors,
    const BattleSceneUnitStore& units,
    const KysChess::Battle::BattleRuntimeSession* session,
    int inspectedUnitId, Rect sceneSource, UiSize canvas,
    std::vector<BattleScenePieceHitTarget>& hits,
    std::vector<Engine::SquareTextureDraw>& draws, std::pmr::memory_resource* frameMemory)
{
    using namespace BattleSceneRenderMath;
    sortRoleBarAnchors(anchors, inspectedUnitId);

    std::pmr::vector<UiRect> hpRects(frameMemory);
    std::pmr::vector<UiRect> stackBounds(frameMemory);
    hpRects.reserve(anchors.size());
    stackBounds.reserve(anchors.size());
    for (const auto& anchor : anchors)
    {
        const auto& unit = units.requireRuntimeUnit(anchor.unitId);
        const bool controlled = session && unit.feignedDeathFrames == 0
            && session->runtime().units.require(anchor.unitId).controlled();
        const auto hp = roleHealthBar(anchor.head, sceneSource.y);
        hpRects.push_back(hp);
        stackBounds.push_back(roleBarStackBounds(hp, unit.feignedDeathFrames > 0, controlled));
    }

    std::pmr::vector<float> opacities(frameMemory);
    opacities.reserve(anchors.size());
    for (std::size_t i = 0; i < anchors.size(); ++i)
    {
        const auto& anchor = anchors[i];
        const auto& unit = units.requireRuntimeUnit(anchor.unitId);
        const bool inspected = anchor.unitId == inspectedUnitId;
        const bool keepFull = inspected || unit.feignedDeathFrames > 0
            || isLowHealthForBarPriority(unit.vitals.hp, unit.vitals.maxHp);
        opacities.push_back(!keepFull && isRoleBarOccludedByFront(stackBounds, i)
            ? OverlapBackBarOpacity : 1.0f);
    }

    forEachSortedRoleBar(anchors, inspectedUnitId,
        [&](std::size_t index, const RoleBarAnchor& anchor, BarLayer layer, bool inspected)
        {
            appendStatusBar(units.requireRuntimeUnit(anchor.unitId),
                units.requirePresentation(anchor.unitId),
                hpRects[index], layer, inspected, opacities[index],
                session, sceneSource, canvas, hits, draws);
        });
}

void drawBattleClockPanel(int battleFrame, double presentedFps)
{
    using namespace KysChess::ChessUiStyle;
    const std::string timeText = KysChess::BattleTerms::formatBattleSecondsFixed2(battleFrame);
    const std::string frameText = KysChess::BattleTerms::formatBattleFrames(battleFrame);
    std::string fpsText;
    std::format_to(std::back_inserter(fpsText), "{:.0f} FPS", presentedFps);
    const int timeX = 98;
    const int frameX = std::max(162, timeX + KysChess::displayTextAdvance(timeText, Type::metadata) + 12);
    const int fpsX = std::max(frameX + 64, frameX + KysChess::displayTextAdvance(frameText, Type::metadata) + 12);
    const int panelW = fpsX + KysChess::displayTextAdvance(fpsText, Type::metadata) - Spacing::gutter + 12;
    panel(Spacing::gutter, battleClockTop, panelW, battleClockHeight, panelFill);
    auto* font = Font::getInstance();
    const int textY = battleClockTop + (battleClockHeight - Type::metadata) / 2;
    font->draw("戰鬥時間", Type::metadata, 26, textY, ink);
    font->draw(timeText, Type::metadata, timeX, textY, ink);
    font->draw(frameText, Type::metadata, frameX, textY, muted);
    font->draw(fpsText, Type::metadata, fpsX, textY, muted);
}

void drawBattleControls(const BattleSceneHudControlState& state)
{
    if (state.isFormationPreview) return;
    int uiW = 0;
    int uiH = 0;
    Engine::getInstance()->getUISize(uiW, uiH);
    const auto layout = makeBattleControlLayout(uiW);
    const std::string speedText(battleSpeedDisplayText(state.playbackSpeed));
    const std::string paperViewText(battlePaperViewDisplayText(state.paperView));
    const std::string cameraModeText(state.followingUnit ? "鎖定" : battleCameraModeDisplayText(state.cameraAutoCenter));

    const auto pointer = PointerInput::instance().logicalPointerUiPosition();
    const bool hasMouseHover = PointerInput::instance().hasMouseHover();
    const BattleControlId hoveredControl = hasMouseHover ? layout.hitTest(pointer) : BattleControlId::None;
    using namespace KysChess::ChessUiStyle;
    enum class ControlTier { Primary, Secondary, Destructive };
    const auto drawControl = [&](BattleControlId id, const std::string& caption, Icon symbol,
        bool enabled = true, ControlTier tier = ControlTier::Primary) {
        const auto rect = *layout.rect(id);
        const bool hovered = enabled && hoveredControl == id;
        panel(rect, panelFill);
        if (hovered) panel(rect, tier == ControlTier::Destructive ? destructiveFill : activeFill);
        const auto color = !enabled ? muted
            : tier == ControlTier::Destructive ? negative
            : tier == ControlTier::Secondary ? (hovered ? ink : muted)
            : gold;
        asset("chess-preparation", iconId(symbol), {rect.x + 18, rect.y + 7, 28, 28}, false, color);
        const int textWidth = Font::getTextDrawSize(caption) * 16 / 2;
        label(caption, 16, rect.x + (rect.w - textWidth) / 2, rect.y + 42, color, rect.w - 8);
    };
    drawControl(BattleControlId::Speed, speedText, Icon::Speed);
    drawControl(BattleControlId::PaperView, paperViewText, state.paperView ? Icon::View3D : Icon::View2D, state.canPaperView, ControlTier::Secondary);
    drawControl(BattleControlId::CameraMode, cameraModeText, state.cameraAutoCenter ? Icon::CameraFollow : Icon::CameraFree, true, ControlTier::Secondary);
    drawControl(BattleControlId::Log, "日誌", Icon::List);
    drawControl(BattleControlId::Pause, state.paused ? "繼續" : "暫停", state.paused ? Icon::Play : Icon::Pause, state.canPause || state.paused);
    if (state.replay) drawControl(BattleControlId::Surrender, "跳過", Icon::Right);
    else drawControl(BattleControlId::Surrender, "投降", Icon::Flag, !state.battleEnded, ControlTier::Destructive);

    std::string hoverTip;
    switch (hoveredControl)
    {
    case BattleControlId::Speed:
        hoverTip = "切換戰鬥速度（快捷鍵 F）";
        break;
    case BattleControlId::PaperView:
        hoverTip = state.canPaperView ? "切換紙片3D／經典2D視角" : "目前環境不支援紙片3D視角";
        break;
    case BattleControlId::CameraMode:
        hoverTip = state.followingUnit ? "解除棋子鎖定，切回鏡頭模式（快捷鍵 O）" : "切換自動跟隨／手動拖曳鏡頭（快捷鍵 O）";
        break;
    case BattleControlId::Log:
        hoverTip = "開啟即時戰鬥日誌（快捷鍵 L）";
        break;
    case BattleControlId::Pause:
        hoverTip = state.paused ? "繼續戰鬥（空白鍵）"
            : state.canPause ? "暫停戰鬥（空白鍵）" : "目前無法暫停";
        break;
    case BattleControlId::Surrender:
        hoverTip = state.replay ? "跳過剩餘重播"
            : state.battleEnded ? "戰鬥已結束" : "提前結束戰鬥（無懲罰，可調整陣容重試）";
        break;
    default:
        break;
    }
    if (!hoverTip.empty())
    {
        constexpr int fontSize = 16;
        const int tipW = std::min(uiW - 24, KysChess::displayTextAdvance(hoverTip, fontSize) + 28);
        const UiRect tipFrame{ uiW - 12 - tipW, 158, tipW, 34 };
        popupSurface(tipFrame);
        label(hoverTip, fontSize, tipFrame.x + 14, tipFrame.y + 9, ink, tipW - 24);
    }
}
}    // namespace BattleSceneHud
