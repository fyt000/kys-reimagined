#include "BattleSceneHud.h"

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

struct RuntimeFrozenStatus
{
    int frames{};
    int maxFrames{};
};

RuntimeFrozenStatus runtimeFrozenStatusForUnit(
    const KysChess::Battle::BattleRuntimeSession* session,
    int unitId)
{
    if (session == nullptr)
    {
        return {};
    }
    const auto& record = session->runtime().units.require(unitId);
    return {
        record.status.effects.remainingFrames(KysChess::BattleStatusKind::Stun),
        record.status.effects.maximumFrames(KysChess::BattleStatusKind::Stun),
    };
}

void appendStatusBar(
    const KysChess::Battle::BattleRuntimeUnit& unit, UiRect hp, BarLayer layer, bool inspected,
    const KysChess::Battle::BattleRuntimeSession* session, Rect source, UiSize canvas,
    std::vector<BattleScenePieceHitTarget>& hits,
    std::vector<Engine::SquareTextureDraw>& draws)
{
    using namespace BattleSceneRenderMath;
    const int barLeft = hp.x;
    const int hpBarY = hp.y;
    const int extraBarY = hpBarY + ActionOffset;

    const auto addRectangle = [&](Rect rect, Color color, std::uint8_t alpha)
    {
        if (rect.w <= 0) return;
        color.a = alpha;
        draws.push_back({rect, color});
    };
    const auto addOutline = [&](int bar_x, int bar_y, int width, int height, Color color, std::uint8_t alpha)
    {
        addRectangle({bar_x - 1, bar_y - 1, width + 2, 1}, color, alpha);
        addRectangle({bar_x - 1, bar_y + height, width + 2, 1}, color, alpha);
        addRectangle({bar_x - 1, bar_y, 1, height}, color, alpha);
        addRectangle({bar_x + width, bar_y, 1, height}, color, alpha);
    };

    const auto renderBar = [&](int y, int height, int value, int maximum, Color fill)
    {
        if (maximum <= 0) return 0;
        const int filled = statusBarFillWidth(value, maximum);
        addRectangle({barLeft - 1, y - 1, StatusBarWidth + 2, height + 2}, KysChess::ChessUiStyle::panelFill, 245);
        addRectangle({barLeft, y, filled, height}, fill, 255);
        hits.push_back({unit.id, barHitBounds({barLeft, y, StatusBarWidth, height}, source, canvas)});
        return filled;
    };

    if (unit.feignedDeathFrames > 0)
    {
        if (layer != BarLayer::Action) return;
        assert(session);
        const auto& recovery = session->runtime().units.require(unit.id).damage.feignedDeath;
        assert(recovery && recovery->config.delayFrames > 0);
        renderBar(extraBarY, StunBarHeight, unit.feignedDeathFrames, recovery->config.delayFrames,
            KysChess::ChessUiStyle::ink);
        return;
    }

    if (layer == BarLayer::Action)
    {
        // The runtime clears cooldownMax when ready, including before the first attack.
        const int maximum = std::max(1, unit.animation.cooldownMax);
        renderBar(extraBarY, CooldownBarHeight, maximum - unit.animation.cooldown,
            maximum, {228, 179, 103, 255});

        const auto frozen = runtimeFrozenStatusForUnit(session, unit.id);
        if (frozen.frames > 0 && frozen.maxFrames > 0)
        {
            // Leave one dark pixel between attack progress and the stun countdown.
            renderBar(extraBarY + CooldownBarHeight + 1, StunBarHeight - CooldownBarHeight - 1,
                frozen.frames, frozen.maxFrames, KysChess::ChessUiStyle::context);
        }
        return;
    }
    if (layer == BarLayer::Mana)
    {
        renderBar(hpBarY + ManaOffset, ManaBarHeight, unit.vitals.mp, unit.vitals.maxMp, KysChess::ChessUiStyle::mana);
        return;
    }

    const Color teamColor = unit.team == 1 ? KysChess::ChessUiStyle::enemyHealth : KysChess::ChessUiStyle::allyHealth;

    if (session && unit.vitals.hp > 0)
    {
        const auto& effects = session->runtime().effectRules;
        for (const auto& bound : effects.rules())
        {
            if (bound.binding.ownerUnitId != unit.id
                || bound.rule().observation != KysChess::EffectObservationScope::ComboMemberEventSource)
                continue;
            const int count = effects.runtime(bound.binding, bound.rule().id).eligibleEventCount
                % bound.rule().everyNthEvent;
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

    const int hpFillWidth = renderBar(hpBarY, StatusBarHeight, unit.vitals.hp, unit.vitals.maxHp, teamColor);
    if (inspected)
        addOutline(barLeft, hpBarY, StatusBarWidth, StatusBarHeight, KysChess::ChessUiStyle::ink, 255);
    if (hpFillWidth > 0)
    {
        if (unit.shield > 0)
        {
            const int shieldWidth = BattleSceneRenderMath::statusBarFillWidth(unit.shield, unit.vitals.maxHp);
            const int visibleShieldWidth = std::min(shieldWidth, hpFillWidth);
            // Keep the team color visible below the opaque shield stripe.
            addRectangle({barLeft, hpBarY, visibleShieldWidth, 2}, {250, 200, 0, 255}, 255);
        }

        const bool hasDamageBlocks = [&]()
        {
            if (!session)
            {
                return false;
            }
            const auto& record = session->runtime().units.require(unit.id);
            return record.damage.dualWieldBlocksRemaining > 0
                || std::ranges::any_of(record.status.effects.statuses, [](const auto& status)
                {
                    return status.kind == KysChess::BattleStatusKind::DamageBlockLayer && status.stacks > 0;
                });
        }();
        const bool hasDamageProtection = unit.invincible > 0 || hasDamageBlocks;
        if (hasDamageProtection)
        {
            Color protectionColor = hasDamageBlocks
                ? Color{ 135, 215, 255, 255 }
                : Color{ 255, 170, 95, 255 };
            addOutline(barLeft, hpBarY, StatusBarWidth, StatusBarHeight, protectionColor, 255);
            if (inspected)
            {
                // Keep the protection outline intact, with ivory end caps for the selected fighter.
                for (int x : {barLeft - 3, barLeft + StatusBarWidth + 1})
                    addRectangle({x, hpBarY - 1, 2, StatusBarHeight + 2}, KysChess::ChessUiStyle::ink, 255);
            }
        }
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
    std::vector<Engine::SquareTextureDraw>& draws)
{
    BattleSceneRenderMath::forEachRoleBar(anchors, inspectedUnitId,
        [&](const auto& anchor, BarLayer layer, bool inspected)
        {
            const auto hp = BattleSceneRenderMath::roleHealthBar(anchor.head, sceneSource.y);
            appendStatusBar(units.requireRuntimeUnit(anchor.unitId), hp, layer, inspected,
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
    panel(Spacing::gutter, battleClockTop, panelW, battleClockHeight);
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
    using namespace KysChess::ChessUiStyle;
    enum class ControlTier { Primary, Secondary, Destructive };
    const auto drawControl = [&](BattleControlId id, const std::string& caption, Icon symbol,
        bool enabled = true, ControlTier tier = ControlTier::Primary) {
        const auto rect = *layout.rect(id);
        const bool hovered = enabled && layout.hitTest(pointer) == id;
        const Color bg = !hovered ? panelFill : tier == ControlTier::Destructive ? destructiveFill : activeFill;
        UIRenderer::getInstance()->fillRoundedRect(bg, rect.x, rect.y, rect.w, rect.h, 6);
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
    drawControl(BattleControlId::Surrender, "投降", Icon::Flag, !state.battleEnded, ControlTier::Destructive);
}
}    // namespace BattleSceneHud
