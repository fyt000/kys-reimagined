#include "SwarmPlay.h"

#include "Audio.h"
#include "ChessUiCommon.h"
#include "GameUtil.h"
#include "SwarmAssets.h"
#include "SwarmChart.h"
#include "SwarmChoices.h"
#include "SwarmCollection.h"
#include "SwarmGame.h"
#include "SwarmInspection.h"
#include "SwarmMusic.h"
#include "SwarmPause.h"
#include "SwarmRenderer.h"
#include "SwarmUi.h"
#include "UiFlow.h"
#include "UiGeometry.h"
#include "UiRegion.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace KysChess::Swarm
{
namespace
{
using namespace ChessUiStyle;

std::string conditions(const Combat& fight, int unitId)
{
    const auto rows = battlePieceEffectRows(fight.battle.runtime(), unitId);
    std::string text;
    for (int i = 0; i < std::min(2, int(rows.size())); ++i)
    {
        const auto& row = rows[i];
        if (!text.empty()) text += "\n";
        text += row.name;
        if (!row.quantity.empty()) text += "   " + row.quantity;
        if (row.remainingFrames) text += "   " + BattleTerms::formatBattleSeconds(*row.remainingFrames);
        else if (row.durationBudgetFrames) text += "   " + battleInspectorValue(row).text;
        else if (row.icon == BattleEffectIcon::Shield && !row.value.empty()) text += "   " + row.value;
    }
    if (rows.size() > 2) text += std::format("\n點選查看全部 {} 項狀態",rows.size());
    return text;
}

enum class Break { Pause, Effects, Progress, Kit, Map, Pack, Decision, Finished };

class Arena final : public UiScreen<Break>
{
public:
    Arena(Game& game, const Assets& assets, FrameBudget& budget) :
        UiScreen(UiLayer::World), game_(game), assets_(assets), budget_(budget),
        renderer_(assets), chart_(game, renderer_.sight()), music_(battlePlaylist(game.fight().expedition))
    {
        setFrame({0, 0, 1280, 720});
        setRightClickBack(false);
        onBack(resultAction(Break::Pause));
        onShortcut(SDLK_P, resultAction(Break::Pause));
        onShortcut(SDL_GAMEPAD_BUTTON_START, resultAction(Break::Pause));
        pause_ = addChild<UiRegion>(PauseArea);
        pause_->onClick(resultAction(Break::Pause));
        leap_ = addChild<UiRegion>(DashArea);
        leap_->onClick([this] { dash_ = true; });
        guardBtn_ = addChild<UiRegion>(GuardArea);
        guardBtn_->onClick([this] { guard_ = true; });
        counter_ = addChild<UiRegion>(CounterArea);
        counter_->onClick([this] { requestCounter(); });
        nearestAim_ = addChild<UiRegion>(NearestArea);
        cursorAim_ = addChild<UiRegion>(CursorArea);
        nearestAim_->onClick([this] { manualAim_ = false; });
        cursorAim_->onClick([this] { manualAim_ = true; });
        onShortcut(SDLK_TAB, [this] { manualAim_ = !manualAim_; });
        onShortcut(SDLK_M, resultAction(Break::Map));
        onShortcut(SDL_GAMEPAD_BUTTON_BACK, resultAction(Break::Map));
        onShortcut(SDLK_I, resultAction(Break::Pack));
        onShortcut(SDL_GAMEPAD_BUTTON_NORTH, resultAction(Break::Pack));
        pack_ = addChild<UiRegion>();
        pack_->onClick(resultAction(Break::Pack));
        story_ = addChild<UiRegion>();
        story_->onClick(resultAction(Break::Pack));
        radar_ = addChild<UiRegion>();
        radar_->onClick(resultAction(Break::Map));
        for (int i = 0; i < ArtLimit; ++i)
        {
            skills_[i] = addChild<UiRegion>();
            skills_[i]->onClick([this,i] { inspectSkill(i); });
        }
        vitals_ = addChild<UiRegion>(Vitals);
        encounter_ = addChild<UiRegion>();
        vitals_->onClick(resultAction(Break::Effects));
        encounter_->onClick([this] { complete(game_.duel() ? Break::Effects : Break::Progress); });
    }

    Art selectedArt() const { return selectedArt_; }

    UiTask<> showOutcome(UiFlow& ui)
    {
        auto background = ui.openWithoutInput(*this);
        const double start = Engine::getTicks();
        do
        {
            co_await ui.nextDisplayFrame();
            ending_ = float((Engine::getTicks() - start) / 1050.);
        } while (ending_ < 1.f);
    }

    void updateMusic(int second) const
    {
        for (const auto& cue : music_)
        {
            if (cue.second == second + 10) Audio::getInstance()->prefetchMusic(cue.track);
            if (cue.second == second) Audio::getInstance()->playMusic(cue.track);
        }
    }

    UiTask<> map(UiFlow& ui)
    {
        if (game_.owns(Artifact::Map))
        {
            game_.markMapOpened();
            co_await chart_.open(ui);
        }
        else co_await showChessMessage(ui, std::format("繪成山河圖即可永久開啟小地圖。\n{}", artifactHint(game_)), 21);
    }

    UiTask<> simulate(UiFlow& ui)
    {
        double last = Engine::getTicks();
        workMs_ = 0;
        while (true)
        {
            co_await ui.nextDisplayFrame();
            const auto now = Engine::getTicks();
            const double dt = now - std::exchange(last, now);
            if (!isInputOwner())
            {
                workMs_ = 0;
                continue;
            }
            budget_.record(workMs_, dt);
            const auto move = movement();
            const auto aim = manualAimVector();
            clock_.feed(dt);
            while (clock_.step())
            {
                game_.tick({move, std::exchange(dash_, false), std::exchange(release_, false),
                    std::exchange(guard_, false), aim});
                const auto& f = game_.fight();
                if (f.frame % TickRate == 0 && game_.outcome() == Outcome::Playing)
                {
                    updateMusic(f.record.seconds);
                }
                const auto& fb = f.feedback;
                if (fb.shake > 0) renderer_.addShake(fb.shake);
                if (fb.hitstop > 0) clock_.pause(fb.hitstop * (1000.0 / TickRate));
                if (fb.parry)
                {
                    Audio::getInstance()->playASound(assets_.counter(Counter::Mirror).sound);
                    Audio::getInstance()->playESound(assets_.technique(Art::Swords).hitSound);
                    lastSound_ = lastHitSound_ = f.frame;
                }
                else if (f.wave && f.wave->age == 1)
                {
                    Audio::getInstance()->playASound(assets_.counter(f.wave->move).sound);
                    lastSound_ = f.frame;
                }
                else if (f.player.lastCast == f.frame && f.frame - lastSound_ >= 12)
                {
                    Audio::getInstance()->playASound(assets_.technique(f.player.casting).sound);
                    lastSound_ = f.frame;
                }
                if (fb.strongKill || fb.shieldBreak)
                {
                    Audio::getInstance()->playESound(assets_.technique(Art::Dragon).hitSound);
                    lastHitSound_ = f.frame;
                }
                else if (fb.hitArt != Art::Count && f.frame - lastHitSound_ >= (fb.crit ? 3 : 5))
                {
                    Audio::getInstance()->playESound(assets_.technique(fb.hitArt).hitSound);
                    lastHitSound_ = f.frame;
                }
                if (f.player.lastWound == f.frame) Audio::getInstance()->playESound(12);
                if (game_.outcome() != Outcome::Playing || game_.offer())
                {
                    clock_ = {};
                    complete(game_.offer() ? Break::Decision : Break::Finished);
                    co_return;
                }
            }
            simulationMs_ = Engine::getTicks() - now;
        }
    }

private:
    static constexpr Color Backdrop{23, 23, 22, 205};
    static constexpr int Gutter = Spacing::gutter;
    static constexpr int Right = 1280 - Gutter;
    static constexpr int Bottom = 720 - Gutter;
    static constexpr int SlotStep = 50;
    static constexpr UiRect Vitals{Gutter, Gutter, 256, 64};
    static constexpr UiRect Timer{538, Gutter, 204, 46};
    static constexpr UiRect Duel{454, Gutter, 372, 60};
    static constexpr UiRect PauseArea{Right - 198, Gutter, 198, 46};
    static constexpr UiRect Actions{Right - 318, Bottom - 64, 318, 64};
    static constexpr UiRect CounterArea{Actions.x, Actions.y, 106, Actions.h};
    static constexpr UiRect GuardArea{Actions.x + 106, Actions.y, 106, Actions.h};
    static constexpr UiRect DashArea{Actions.x + 212, Actions.y, 106, Actions.h};
    static constexpr UiRect AimArea{Actions.x, Actions.y - 36, Actions.w, 30};
    static constexpr UiRect NearestArea{AimArea.x, AimArea.y, AimArea.w / 2, AimArea.h};
    static constexpr UiRect CursorArea{AimArea.x + NearestArea.w, AimArea.y, NearestArea.w, AimArea.h};
    Game& game_;
    const Assets& assets_;
    FrameBudget& budget_;
    DisplayClock clock_;
    double simulationMs_{}, drawStart_{}, workMs_{};
    Renderer renderer_;
    Chart chart_;
    const Playlist music_;
    std::array<UiRegion*,ArtLimit> skills_{};
    std::array<Art,ArtLimit> arts_{};
    int skillCount_{};
    Art selectedArt_{};
    UiRegion *radar_{}, *vitals_{}, *encounter_{};
    HudBadges playerBadges_, enemyBadges_;
    UiRegion *pack_{}, *story_{};
    Art hoveredArt_ = Art::Count;
    const Landmark* hoveredSite_{};
    UiRect hoveredBox_{};
    int lastSound_ = -30;
    int lastHitSound_ = -30;
    bool dash_{};
    bool guard_{};
    bool release_{};
    bool manualAim_{};
    int hintUntil_{};
    bool mouse_{};
    enum class Input { Keyboard, Gamepad, Touch };
    Input input_ = GameUtil::isMobileDevice() ? Input::Touch : Input::Keyboard;
    std::optional<TouchFingerKey> stick_;
    UiPoint origin_{}, pointer_{};
    UiRegion* pause_{};
    UiRegion* leap_{};
    UiRegion* guardBtn_{};
    UiRegion* counter_{};
    UiRegion* nearestAim_{};
    UiRegion* cursorAim_{};

    // The chess acrylic layer reuses one blurred world image across all panels.
    // Keep the flat tint on software and whenever adaptive detail drops.
    void hudPanel(UiRect box) const
    {
        if (budget_.allowsAcrylic()) panel(box);
        else panel(box, Backdrop);
    }

    static void highlight(UiRegion* region, std::optional<UiRect> area = {})
    {
        const auto state = region->interaction();
        if (state.hovered || state.focused) controlSurface(UiGeometry::inset(area.value_or(region->bounds()), 3), state);
    }

    static UiRect withBadges(UiRect box, HudBadges& row, const Battle::BattleRuntimeUnitRecord& unit, int sinceWound = -1)
    {
        row.layout(unit, box.w, [](int amount) { return displayTextAdvance(std::to_string(amount), 14); }, sinceWound);
        if (!row.items.empty() || row.hidden) box.h += 31;
        return box;
    }

    void inspectSkill(int slot)
    {
        selectedArt_ = arts_[slot];
        complete(Break::Kit);
    }

    void layout() override
    {
        const auto& f = game_.fight();
        const auto* enemy = game_.duel();
        vitals_->setFrame(withBadges(Vitals, playerBadges_, *f.player.unit,
            f.player.lastWound ? f.frame - f.player.lastWound : -1));
        encounter_->setFrame(enemy ? withBadges(Duel, enemyBadges_, *enemy->unit) : Timer);
        skillCount_ = 0;
        for (int i = 0; i < id(Art::Count); ++i)
            if (f.build.rank(Art(i))) arts_[skillCount_++] = Art(i);
        const UiRect slots{Gutter, Actions.y, 12 + SlotStep * skillCount_, Actions.h};
        for (int i = 0; i < ArtLimit; ++i)
        {
            skills_[i]->setVisible(i < skillCount_);
            skills_[i]->setFrame({slots.x + 6 + i*SlotStep, slots.y, SlotStep, slots.h});
        }
        pack_->setFrame({slots.x + slots.w, slots.y, 62, slots.h});
        const UiRect radar{PauseArea.x, PauseArea.y + PauseArea.h, PauseArea.w, game_.owns(Artifact::Map) ? 132 : 48};
        radar_->setFrame(radar);
        const auto& legacy = f.expedition.legacy;
        story_->setVisible(legacy.tracked >= 0 && !legacy.stories[legacy.tracked].complete());
        story_->setFrame({radar.x, radar.y + radar.h, radar.w, 42});
    }

    Pointf movement()
    {
        auto& pads = Engine::getInstance()->gamepads;
        const auto held = [](SDL_Keycode k) { return Engine::checkKeyPress(k); };
        const int horizontal = int(held(SDLK_D) || held(SDLK_RIGHT) || pads.input(SDL_GAMEPAD_BUTTON_DPAD_RIGHT))
            - int(held(SDLK_A) || held(SDLK_LEFT) || pads.input(SDL_GAMEPAD_BUTTON_DPAD_LEFT));
        const int vertical = int(held(SDLK_S) || held(SDLK_DOWN) || pads.input(SDL_GAMEPAD_BUTTON_DPAD_DOWN))
            - int(held(SDLK_W) || held(SDLK_UP) || pads.input(SDL_GAMEPAD_BUTTON_DPAD_UP));
        if (horizontal || vertical) return {float(horizontal), float(vertical)};
        const Pointf stick{pads.input(SDL_GAMEPAD_AXIS_LEFTX) / 32768.f, pads.input(SDL_GAMEPAD_AXIS_LEFTY) / 32768.f};
        if (lengthSquared(stick) > .08f)
        {
            input_ = Input::Gamepad;
            return stick;
        }
        if (mouse_ || stick_)
        {
            const auto offset = pointer_ - origin_;
            const auto aim = Projection.world({offset.x, offset.y});
            if (lengthSquared(aim) > 10 * 10) return aim;
        }
        return {};
    }

    Pointf manualAimVector() const
    {
        if (!manualAim_ || stick_) return {};
        const auto cursor = PointerInput::instance().logicalPointerUiPosition();
        const auto aim = Projection.world({cursor.x, cursor.y}, {}, ViewCenter);
        return lengthSquared(aim) > 8.f * 8.f ? aim : Pointf{};
    }

    void requestCounter()
    {
        const auto& f = game_.fight();
        if (f.player.held == Counter::Count) hintUntil_ = f.frame + ticks(2.5f);
        else release_ = true;
    }

    bool onButtonInput(ShortcutKey key, bool pressed, bool repeated) override
    {
        if (pressed) input_ = std::holds_alternative<SDL_GamepadButton>(key) ? Input::Gamepad : Input::Keyboard;
        if (key == ShortcutKey(SDLK_Q) || key == ShortcutKey(SDL_GAMEPAD_BUTTON_WEST))
        {
            if (pressed && !repeated) requestCounter();
            return true;
        }
        if (key == ShortcutKey(SDLK_E) || key == ShortcutKey(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER))
        {
            if (pressed && !repeated) guard_ = true;
            return true;
        }
        if (key != ShortcutKey(SDLK_SPACE) && key != ShortcutKey(SDL_GAMEPAD_BUTTON_SOUTH)
            && key != ShortcutKey(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) return false;
        if (pressed && !repeated) dash_ = true;
        return true;
    }

    PointerResult onPointerEvent(const PointerEvent& event) override
    {
        using enum PointerPhase;
        if (event.phase == Cancel)
        {
            mouse_ = false;
            stick_.reset();
            dash_ = guard_ = release_ = false;
            return PointerResult::Handled;
        }
        if (event.phase == ButtonDown && event.button == SDL_BUTTON_RIGHT && event.insidePresent)
        {
            input_ = Input::Keyboard;
            guard_ = true;
            return PointerResult::Handled;
        }
        if (event.phase == ButtonDown && event.button == SDL_BUTTON_LEFT && event.insidePresent)
        {
            input_ = Input::Keyboard;
            mouse_ = true;
            origin_ = {ViewCenter.x, ViewCenter.y};
            pointer_ = event.uiPosition;
            return PointerResult::Captured;
        }
        if (mouse_ && event.phase == Motion) pointer_ = event.uiPosition;
        if (event.phase == ButtonUp && event.button == SDL_BUTTON_LEFT) mouse_ = false;
        return PointerResult::Ignored;
    }

    TouchPolicy touchPolicy() const override { return TouchPolicy::DirectTouch; }
    void onDirectTouch(const PointerEvent& event) override
    {
        using enum PointerPhase;
        if (event.phase == Cancel && event.cancelScope == TouchCancelScope::All)
        {
            stick_.reset();
            dash_ = guard_ = release_ = false;
            return;
        }
        if (event.phase == ButtonDown && event.insidePresent)
        {
            input_ = Input::Touch;
            for (int i = 0; i < ArtLimit; ++i)
                if (skills_[i]->inSideUi(event.uiPosition)) return inspectSkill(i);
            if (radar_->bounds().contains(event.uiPosition)) complete(Break::Map);
            else if (pack_->bounds().contains(event.uiPosition) || (story_->getVisible() && story_->bounds().contains(event.uiPosition)))
                complete(Break::Pack);
            else if (vitals_->bounds().contains(event.uiPosition)) complete(Break::Effects);
            else if (encounter_->bounds().contains(event.uiPosition)) complete(game_.duel() ? Break::Effects : Break::Progress);
            else if (PauseArea.contains(event.uiPosition)) complete(Break::Pause);
            else if (DashArea.contains(event.uiPosition)) dash_ = true;
            else if (GuardArea.contains(event.uiPosition)) guard_ = true;
            else if (CounterArea.contains(event.uiPosition)) requestCounter();
            else if (AimArea.contains(event.uiPosition)) manualAim_ = CursorArea.contains(event.uiPosition);
            else if (!stick_)
            {
                stick_ = event.contact();
                pointer_ = origin_ = event.uiPosition;
            }
        }
        if (stick_ != event.contact()) return;
        if (event.phase == Motion) pointer_ = event.uiPosition;
        if (event.phase == ButtonUp || event.phase == Cancel) stick_.reset();
    }

    void drawBackground() override
    {
        drawStart_ = Engine::getTicks();
        renderer_.draw(game_, clock_.sample(), budget_.reduced());
    }

    void markers(const Combat& f, bool fighting)
    {
        hoveredSite_ = nullptr;
        const auto pos = clock_.sample().position(f.player);
        const auto* target = chart_.target();
        const auto* pin = chart_.pinned();
        const auto* survey = game_.owns(Artifact::Map) ? nullptr : &f.world.surveyTarget();
        const auto pointer = PointerInput::instance().logicalPointerUiPosition();
        const bool hover = pointerOver() && !mouse_;
        const auto& trial = game_.trial();
        const auto marker = [&](Source source, Pointf position, const Landmark* site) {
            const auto world = project(position, pos);
            const float dx = world.x - ViewCenter.x, dy = world.y - ViewCenter.y;
            constexpr Table<Source, int> lift{0, 63, 95, 108, 62, 104, 115, 99, 116, 72, 105, 87, 95};
            auto p = world - Pointf{0, site ? float(lift[id(source)]) : 0.f};
            const bool edge = p.x < 30 || p.x > 1250 || p.y < 28 || p.y > 684;
            // The seal or drum circle itself is the cue while on screen.
            if (!site && !edge) return;
            if (edge)
            {
                const bool discovery = site == survey || source == Source::Shrine;
                if (site && (site != target || (fighting && !pin && !discovery) || trial.remaining)) return;
                const float r = 1/std::max(std::abs(dx) / 592, std::abs(dy) / (dy < 0 ? 266 : 222));
                p = ViewCenter + Pointf{dx*r, dy*r};
            }
            const auto rightPanel = story_->getVisible() ? story_->bounds() : radar_->bounds();
            if (p.x < Vitals.x + Vitals.w + 24) p.y = std::max(p.y, Vitals.y + Vitals.h + 62.f);
            if (p.x > rightPanel.x - 100) p.y = std::max(p.y, rightPanel.y + rightPanel.h + 30.f);
            const auto center = encounter_->bounds();
            if (p.x > center.x - 100 && p.x < center.x + center.w + 24)
                p.y = std::max(p.y, center.y + center.h + 61.f);
            if (trial.remaining && std::abs(p.x-640) < 221) p.y = std::min(p.y, 525.f);
            else if (p.x < pack_->bounds().x + pack_->bounds().w + 24 || p.x > Actions.x - 100)
                p.y = std::min(p.y, Actions.y - 36.f);
            if (std::abs(p.x-640) < 87 && p.y > 286 && p.y < 418) p.y = 281;
            const auto& style = siteStyle(source);
            const int x = int(p.x), y = int(p.y);
            const UiRect box{x-16, y-16, 32, 32};
            const bool hot = site && hover && UiGeometry::inset(box,-5).contains(pointer);
            siteBadge(source, box, hot || !site || site == pin || site == survey || source == Source::Shrine);
            if (edge)
            {
                const auto d = direction({dx,dy});
                heading({x+d.x*26, y+d.y*26}, d, 14, style.tint);
            }
            else symbol(Icon::Down, {x-6, y+17, 12, 9}, style.tint);
            if (hot)
            {
                hoveredSite_ = site;
                hoveredBox_ = box;
            }
            const int distance = distanceTo(position, pos);
            if (edge || site == pin || site == survey || distance <= 5)
            {
                const bool left = x > 1042;
                const auto caption = edge ? std::format("{} 丈", distance) : std::string(siteName(source));
                const int width = displayTextAdvance(caption, 16) + 20;
                const UiRect textBox{left ? x-width-21 : x+21, y-13, width, 26};
                panel(textBox, {21, 22, 20, 210});
                centered(caption, 16, textBox, style.tint);
            }
        };
        for (const auto& site : f.world.sites())
            if (chart_.discovered(site)) marker(site.source, site.position, &site);
        if (const auto destination = trial.destination()) marker(trial.source, *destination, nullptr);
    }

    void badges(const HudBadges& row, UiRect anchor, bool right) const
    {
        int edge = right ? anchor.x + anchor.w : anchor.x;
        const int y = anchor.y + anchor.h + 5;
        for (const auto& [badge, width] : row.items)
        {
            const int x = right ? edge - width : edge;
            const auto tint = badge.negative ? negative : badge.icon == BattleEffectIcon::Shield ? context
                : badge.durationBudgetFrames ? exclusive : gold;
            panel({x, y, width, 26}, {20, 23, 25, 203});
            asset("chess-status", int(badge.icon), {x + 5, y + 4, 18, 18}, false, tint);
            if (badge.amount) label(std::to_string(badge.amount), 14, x + 26, y + 6, ink);
            edge += right ? -width - HudBadges::Gap : width + HudBadges::Gap;
        }
        constexpr int countWidth = HudBadges::OverflowWidth;
        if (row.hidden) centered(std::format("+{}", row.hidden), 14,
            {right ? edge - countWidth : edge, y, countWidth, 26}, ink);
    }

    void encounter(const Combat& f, const Enemy* enemy)
    {
        const auto box = enemy ? Duel : Timer;
        const int now = f.record.seconds;
        hudPanel(box);
        highlight(encounter_, box);
        centered(duration(now), 23, {box.x, box.y, 88, box.h}, ink);
        auto* ui = UIRenderer::getInstance();
        ui->fillColor(line, box.x + 88, box.y + 11, 1, box.h - 22);
        if (enemy)
        {
            const bool keeper = enemy->kind == Kind::Keeper;
            const bool champion = enemy->kind == Kind::Champion;
            const bool foshan = enemy->kind == Kind::FengGuard;
            const bool secret = enemy->kind == Kind::HiddenBoss;
            const auto name = game_.opponent(enemy).name;
            const auto accent = keeper || (foshan && f.fengPatched) ? context : enemy->unit->invincible ? gold : negative;
            if (keeper) symbol(Icon::Book, {box.x + 103, box.y + 15, 30, 30}, context);
            else drawImage("head", enemy->unit->headId, {box.x + 94, box.y + 6, 48, 48});
            const int x = box.x + 150, y = box.y + 11;
            const auto phase = foshan && f.fengShielded() ? "回鋒破陣" :
                foshan ? std::format("{} ×{}", f.fengPatched ? "削弱" : "凶險", FengGuardCount - f.record.fengGuardsDefeated) :
                keeper ? "奪卷" : enemy->kind == Kind::Elite ? "精銳" :
                champion ? enemy->unit->vitals.hp*2 < enemy->unit->vitals.maxHp ? "狂怒" : "強敵" :
                secret && f.expedition.stage == Stage::Pass ? std::format("已擒 {} 次", enemy->phase) :
                secret && f.expedition.stage == Stage::Sanctum ? std::format("{}/15 層", enemy->phase+1) :
                secret && f.expedition.stage == Stage::Bamboo ? std::format("餘 {} 星", StarCount-f.starsDefeated) :
                enemy->unit->invincible ? "護體" : std::format("第 {} 式", enemy->phase+1);
            label(name, 18, x, y, ink);
            label(phase, 15, x + 90, y + 2, accent);
            float health = float(enemy->unit->vitals.hp) / enemy->unit->vitals.maxHp;
            if (foshan)
            {
                int total{};
                for (const auto& guard : f.crowd.enemies)
                    if (guard.kind == Kind::FengGuard) total += guard.unit->vitals.hp;
                health = float(total) / (FengGuardCount * enemy->unit->vitals.maxHp);
            }
            const auto hp = std::format("{:.0f}%", 100.f*health);
            const UiRect bar{x, y + 27, box.w - 164, 7};
            label(hp, 16, x + bar.w - displayTextAdvance(hp, 16), y + 2, ink);
            meter(bar, health, keeper ? context : enemy->unit->invincible ? gold : enemyHealth);
            badges(enemyBadges_, box, true);
            for (int i = 1; i < enemy->phases; ++i)
                ui->fillColor(darkLabel, bar.x + i*bar.w/enemy->phases, bar.y, 2, bar.h);
        }
        else
        {
            const int next = game_.nextEncounter();
            const int remaining = next - now;
            const auto accent = remaining <= 8 ? negative : gold;
            symbol(next == game_.bossTime() ? Icon::Ultimate : Icon::Duel, {box.x + 103, box.y + 13, 20, 20}, accent);
            centered(duration(remaining), 19, {box.x + 126, box.y, 68, box.h}, accent);
        }
        const auto& trial = game_.trial();
        if (trial.remaining)
        {
            const auto& style = siteStyle(trial.source);
            const int left = (trial.remaining+TickRate-1)/TickRate;
            constexpr UiRect area{474, 566, 332, 54};
            hudPanel(area);
            symbol(style.icon, {area.x + 14, area.y + 13, 28, 28}, style.tint);
            label(trial.title(), 18, area.x + 54, area.y + 10, ink);
            const auto step = trial.source == Source::Drum ?
                std::format("{:.1f} / 10 秒", float(trial.progress)/TickRate) : std::format("{} / 3", trial.progress);
            centered(step, 16, {area.x + 150, area.y + 6, 96, 26}, style.tint);
            centered(std::format("{} 秒", left), 17, {area.x + 256, area.y + 6, 66, 26}, left < 5 ? negative : ink);
            meter({area.x + 54, area.y + 36, area.w - 70, 5}, float(trial.progress)/trial.goal(), style.tint);
        }
    }

    void kit(const Combat& f)
    {
        const auto& p = f.player;
        const int maximum = f.build.stats().life;
        hudPanel(Vitals);
        highlight(vitals_, Vitals);
        drawImage("head", f.player.unit->headId, {Vitals.x + 6, Vitals.y + 6, 52, 52});
        const int x = Vitals.x + 68, width = Vitals.w - 82;
        label(std::format("{} 級", p.level), 16, x, Vitals.y + 10, gold);
        const auto hp = std::format("{} / {}", std::max(p.unit->vitals.hp, 0), maximum);
        label(hp, 17, x + width - displayTextAdvance(hp, 17), Vitals.y + 9, ink);
        meter({x, Vitals.y + 33, width, 8}, float(p.unit->vitals.hp)/maximum, p.unit->vitals.hp*4 < maximum ? enemyHealth : allyHealth);
        meter({x, Vitals.y + 47, width, 4}, std::min(1.f, p.xp/game_.experienceNeeded()),
            p.xp >= game_.experienceNeeded() ? gold : context);
        badges(playerBadges_, Vitals, false);

        const auto bag = pack_->bounds();
        hudPanel({Gutter, bag.y, bag.x + bag.w - Gutter, bag.h});
        auto* ui = UIRenderer::getInstance();
        hoveredArt_ = Art::Count;
        for (int slot = 0; slot < skillCount_; ++slot)
        {
            const Art art = arts_[slot];
            const int rank = f.build.rank(art);
            const auto box = skills_[slot]->bounds();
            const UiRect cell{box.x+4, box.y+7, 42, 42};
            drawImage("chess-magic-icons", f.catalog.move(art).IconID, cell);
            const auto tint = f.build.evolved(art) ? gold : context;
            const bool hot = inspecting(skills_[slot]->interaction());
            if (const auto count = f.formMeter(art); !count.empty())
            {
                const UiRect badge{cell.x,cell.y+23,cell.w,19};
                ui->fillColor({12,17,24,216},badge.x,badge.y,badge.w,badge.h);
                centered(count,14,badge,ink);
            }
            if (hot || f.build.evolved(art)) outline(UiGeometry::inset(cell, -1), hot ? ink : gold);
            if (hot)
            {
                hoveredArt_ = art;
                hoveredBox_ = cell;
            }
            for (int j = 0; j < ArtMax; ++j)
                ui->fillColor(j < rank ? tint : line, cell.x + 1 + j*8, cell.y + 46, 6, 3);
        }
        ui->fillColor(line, bag.x, bag.y + 11, 1, bag.h - 22);
        highlight(pack_);
        int worn{};
        bool canShip{};
        for (int i = 0; i < id(Slot::Count); ++i)
        {
            if (f.build.worn(Slot(i))) ++worn;
            canShip = canShip || game_.canShip(Slot(i));
        }
        symbol(Icon::Armor, {bag.x + 19, bag.y + 8, 24, 24});
        centered(std::format("{} / {}", worn, id(Slot::Count)), 15, {bag.x, bag.y + 36, bag.w, 20}, ink);
        if (canShip) symbol(Icon::Transfer, {bag.x + 41, bag.y + 6, 15, 15}, positive);
        if (input_ == Input::Keyboard) label("I", 14, bag.x + 8, bag.y + 8, muted);

        hudPanel(Actions);
        ui->fillColor(line, GuardArea.x, Actions.y + 11, 1, Actions.h - 22);
        ui->fillColor(line, DashArea.x, Actions.y + 11, 1, Actions.h - 22);
        const bool ready = p.held != Counter::Count;
        const auto action = [this, &f, ready](UiRegion* region, Icon icon, const std::string& text, const char* key, Color tint) {
            const auto area = region->bounds();
            highlight(region);
            if (region == counter_ && ready)
                drawImage("chess-magic-icons", f.catalog.counter(f.player.held).IconID, {area.x+8, area.y+15, 34, 34});
            else symbol(icon, {area.x + 12, area.y + 19, 24, 24}, tint);
            centered(text, 17, {area.x + 39, area.y + (input_ == Input::Touch ? 20 : 8), 60, 23}, tint);
            if (input_ != Input::Touch) centered(key, 14, {area.x + 39, area.y + 32, 60, 22}, muted);
        };
        action(counter_, Icon::Refresh, ready ? Counters[id(p.held)].name : "借招",
            input_ == Input::Gamepad ? "西鍵" : "Q", ready ? context : muted);
        if (ready) outline(UiGeometry::inset(CounterArea, 3), context);
        action(guardBtn_, Icon::Armor, p.guard ? "化勁" : p.guardDelay ? std::format("{:.1f}", float(p.guardDelay)/TickRate) : "護體",
            input_ == Input::Gamepad ? "左肩鍵" : "E / 右鍵", p.guard ? positive : p.guardDelay ? muted : context);
        if (p.guard) outline(UiGeometry::inset(GuardArea, 3), positive);
        if (p.guardDelay)
            meter({GuardArea.x + 10, GuardArea.y + 55, GuardArea.w - 20, 3},
                1.f - float(p.guardDelay)/f.build.stats().guardDelay, context);
        action(leap_, Icon::Speed, p.dashDelay ? std::format("{:.1f}", float(p.dashDelay)/TickRate) : "輕功",
            input_ == Input::Gamepad ? "南鍵" : "空白鍵", p.dashDelay ? muted : gold);
        if (p.dashDelay)
            meter({DashArea.x + 10, DashArea.y + 55, DashArea.w - 20, 3},
                1.f - float(p.dashDelay)/f.build.stats().dashDelay, gold);

        hudPanel(AimArea);
        ui->fillColor(line, CursorArea.x, AimArea.y + 5, 1, AimArea.h - 10);
        const auto mode = [&](UiRegion* region, const char* name, bool selected) {
            const auto box = region->bounds();
            highlight(region);
            if (selected)
            {
                symbol(Icon::RangedStrike, {box.x + 13, box.y + 6, 18, 18}, gold);
                ui->fillColor(gold, box.x + 10, box.y + box.h - 3, box.w - 20, 2);
            }
            else if (input_ == Input::Keyboard) alignRight("Tab", 13, box.x + box.w - 10, box.y + 8, muted);
            label(name, 15, box.x + 42, box.y + 7, selected ? gold : ink);
        };
        mode(nearestAim_, "攻擊最近", !manualAim_);
        mode(cursorAim_, "鎖定滑鼠", manualAim_);
    }

    void navigation(const Combat& f)
    {
        const auto radar = radar_->bounds();
        const auto quest = story_->bounds();
        hudPanel({PauseArea.x, PauseArea.y, PauseArea.w,
            PauseArea.h + radar.h + (story_->getVisible() ? quest.h : 0)});
        highlight(pause_);
        symbol(Icon::Sword, {PauseArea.x + 14, PauseArea.y + 12, 22, 22}, gold);
        label(std::to_string(f.record.kills), 20, PauseArea.x + 48, PauseArea.y + 12, ink);
        UIRenderer::getInstance()->fillColor(line, Right - 48, PauseArea.y + 11, 1, 24);
        symbol(Icon::Pause, {Right - 33, PauseArea.y + 14, 18, 18}, ink);
        if (game_.owns(Artifact::Map))
        {
            const UiRect map{radar.x + 6, radar.y, radar.w - 12, radar.h - 6};
            chart_.draw(map, .123f, false, clock_.sample());
            if (const auto* camp = f.world.localCamp(f.player.position))
            {
                const UiRect name{map.x+3, map.y+3, 82, 24};
                panel(name, Backdrop);
                centered(camp->name, 15, name, gold);
            }
            const UiRect tag{map.x+map.w-27, map.y+map.h-25, 23, 21};
            panel(tag, Backdrop);
            if (input_ == Input::Keyboard) centered("M", 15, tag, ink);
            else symbol(Icon::Map, UiGeometry::inset(tag, 3), ink);
            if (radar_->interaction().hovered) outline(map, gold);
        }
        else
        {
            highlight(radar_);
            const auto& target = f.world.surveyTarget();
            const auto delta = target.position - clock_.sample().position(f.player);
            siteBadge(target.source, {radar.x + 10, radar.y + 7, 30, 30});
            label(siteName(target.source), 16, radar.x + 49, radar.y + 14, ink);
            centered(std::format("{} 丈", distanceTo(target.position, f.player.position)), 15,
                {radar.x + 102, radar.y + 10, 54, 24}, context);
            heading({radar.x + 174.f, radar.y + 22.f}, Projection.screen(delta), 18, context);
        }
        if (story_->getVisible())
        {
            const auto& legacy = f.expedition.legacy;
            const int i = legacy.tracked;
            const auto& story = Quests[i];
            const auto& goal = story.tasks[legacy.stories[i].step];
            const int progress = game_.progress(Quest(i));
            const auto tint = progress == goal.target ? positive : context;
            highlight(story_);
            symbol(progress == goal.target ? Icon::Victory : Icon::Flag, {quest.x + 14, quest.y + 9, 19, 19}, tint);
            label(story.name, 16, quest.x + 44, quest.y + 11, ink);
            centered(std::format("{}/{}", progress, goal.target), 15, {quest.x + 126, quest.y + 6, 64, 25}, tint);
        }
    }

    void drawTopmostOverlay() override
    {
        if (!isInputOwner() || stick_ || mouse_) return;
        const auto& f = game_.fight();
        if (hoveredArt_ != Art::Count) return previewArt(hoveredBox_, f, hoveredArt_);
        if (hoveredSite_) return previewSite(*hoveredSite_, hoveredBox_, f.player.position);
        const bool keyboard = input_ == Input::Keyboard;
        if (pause_->interaction().hovered)
        {
            const auto fps = Engine::getInstance()->presentedFps();
            std::string shortcut = keyboard ? "Esc   /   P" : input_ == Input::Gamepad ? "開始鍵" : "";
            if (fps > 0)
            {
                if (!shortcut.empty()) shortcut += "      ·      ";
                shortcut += std::format("{:.0f} FPS", fps);
            }
            return preview(PauseArea, "暫停", "調整音量與顯示設定、查看屬性與行囊，或撤離結算。", gold, shortcut);
        }
        if (leap_->interaction().hovered) return preview(DashArea, "輕功", "向前疾行，穿過敵陣時可借一招。牆壁會擋住去路。", gold, keyboard ? "空白鍵" : "");
        if (guardBtn_->interaction().hovered)
            return preview(GuardArea, "化勁護體", percentageText<"立即凝結真氣護盾並消去近身飛矢。開盾前 0.28 秒受擊可觸發「完美化勁」：免傷、震暈四周、回氣時間 -#%，並直接借招！", Balance::ParryCooldown>.data(),
                context, keyboard ? "E 或滑鼠右鍵" : input_ == Input::Gamepad ? "左肩鍵" : "");
        if (nearestAim_->interaction().hovered)
            return preview(NearestArea, "攻擊最近", "自動攻擊射程內離你最近的敵人。", gold, keyboard ? "按 Tab 切換" : "");
        if (cursorAim_->interaction().hovered)
            return preview(CursorArea, "鎖定滑鼠", "朝游標方向自動出招。需要指定敵人的招式會選擇射程內最靠近游標的敵人。",
                gold, keyboard ? "按 Tab 切換" : "");
        if (counter_->interaction().hovered)
        {
            const auto held = f.player.held;
            if (held == Counter::Count)
                return preview(CounterArea, "斗轉星移", "輕功穿過敵人、暗器或落地重擊，借來一招。落地後的護身時間不算。",
                    gold, keyboard ? "只能留一招   ·   按 Q 或點選還招" : "只能留一招");
            const auto& move = Counters[id(held)];
            return preview(CounterArea, std::format("斗轉星移  ·  {}", move.name), move.description, context,
                keyboard ? "按 Q 或點選還招，閃避時仍可保留。" : "閃避時仍可保留。");
        }
        if (pack_->interaction().hovered) return preview(pack_->bounds(),"隨身行裝","查看裝備、套裝、特質與本境隱聞。取得歸雁令後可將裝備寄回藏兵庫。",
            gold, keyboard ? "I   ·   查看或寄回行裝" : input_ == Input::Gamepad ? "北鍵" : "");
        if (story_->getVisible() && story_->interaction().hovered)
        {
            const auto& legacy = f.expedition.legacy;
            const auto i = legacy.tracked;
            const auto& quest = Quests[i];
            return preview(story_->bounds(),quest.name,quest.tasks[legacy.stories[i].step].text,context,
                std::format("完成三章解鎖特質「{}」",Traits[id(quest.teaches)].name));
        }
        if (radar_->interaction().hovered)
        {
            const auto box = radar_->bounds();
            if (!game_.owns(Artifact::Map)) return preview(box, "山河圖", Artifacts[id(Artifact::Map)].clue, context, artifactHint(game_));
            return preview(box, Stages[id(f.expedition.stage)].name, "亮處是視野，暗處是走過的路。紅點是可見的敵人。",
                gold, keyboard ? "M   ·   尋訪奇遇   ·   開圖時暫停計時" : "尋訪奇遇   ·   開圖時暫停計時");
        }
        if (vitals_->interaction().hovered)
        {
            const auto& hero = Heroes[id(f.expedition.hero)];
            auto details = conditions(f, f.player.unit->id);
            if (!details.empty()) details += "\n";
            const int wait = (game_.levelWait() + TickRate - 1) / TickRate;
            details += std::format("閱歷   {:.0f} / {}      {}", f.player.xp, game_.experienceNeeded(),
                f.player.xp >= game_.experienceNeeded() ? std::format("{} 秒後升級，餘量保留", wait) : "拾取玉露可升級");
            return preview(vitals_->bounds(), hero.name,
                std::format("{}\n【{}】{}", hero.trait, hero.powerName, hero.powerDesc), gold, details);
        }
        if (encounter_->interaction().hovered)
        {
            const auto box = encounter_->bounds();
            const auto& stage = Stages[id(f.expedition.stage)];
            const auto* enemy = game_.duel();
            auto details = enemy ? conditions(f, enemy->unit->id) : std::string{};
            if (!details.empty()) details += "\n";
            if (enemy && enemy->kind == Kind::Keeper)
                return preview(box, "守卷人", Pages[id(f.expedition.stage)].technique, context, details + "擊破後尋回殘卷");
            const auto foe = game_.opponent(enemy);
            if (enemy && enemy->kind == Kind::Elite)
                return preview(box, std::format("{}  ·  {}", enemy->faction().name, foe.name), foe.hint, negative,
                    details + "擊破精銳可得寶匣，仍在陣中的部眾會短暫暈眩。");
            const auto sky = f.world.climate(f.frame, f.player.position).sky;
            return preview(box, std::format("{}  ·  {}", enemy ? "交戰中" : "下一戰", foe.name),
                foe.hint, negative, details + std::format("{}  ·  第{}波  ·  夢主 {} 現身",
                    weatherName(sky), game_.wave(), duration(stage.seconds)));
        }
    }

    float ending_{};

    void drawOutcome() const
    {
        const auto style = outcomeStyle(game_.outcome());
        const int direction = game_.outcome() == Outcome::Victory ? -1 : 1;
        auto* ui = UIRenderer::getInstance();
        const float reveal = std::min(1.f, ending_ * 4);
        const float ease = reveal * (2 - reveal);
        auto wash = style.wash;
        wash.a = uint8_t(ease * (190 - 70 * ending_));
        ui->fillColor(wash, 0, 0, 1280, 720);

        const int y = 243 + int(direction * (ending_ * 18 - 12));
        const int reach = int(225 * ease);
        auto light = style.accent;
        light.a = uint8_t(220 * ease);
        for (int side : {-1, 1})
        {
            const int x = 640 + side * 135;
            ui->fillColor(light, side < 0 ? x - reach : x, y, reach, 1);
            ui->fillRoundedRect(light, x - 3, y - 3, 6, 6, 3);
        }
        for (int i = 0; i < 52; ++i)
        {
            const int x = 180 + i * 337 % 920 + int(12 * std::sin(i + ending_ * 4));
            const int py = 150 + i * 73 % 180 + direction * int(ending_ * (52 + i * 31 % 125));
            light.a = uint8_t(ease * (80 + i * 47 % 170));
            const int size = 2 + i % 4;
            ui->fillRoundedRect(light, x, py, size, size, size / 2);
        }
        const int left = 640 - displayTextAdvance(style.title, 52) / 2;
        ui->drawText(style.title, 52, left, y - 23, {10, 12, 12, 255}, uint8_t(240 * ease));
        ui->drawText(style.title, 52, left, y - 26, style.accent, uint8_t(255 * ease));
        wash.a = uint8_t(255 * std::max(0.f, (ending_ - .75f) * 4));
        ui->fillColor(wash, 0, 0, 1280, 720);
    }

    void draw() override
    {
        if (game_.outcome() != Outcome::Playing) return drawOutcome();
        const auto& f = game_.fight();
        const auto* enemy = game_.duel();
        markers(f, enemy != nullptr);
        encounter(f, enemy);
        kit(f);
        navigation(f);
        std::string message;
        if (f.tower && game_.notice() != Notice::Boss)
        {
            constexpr std::array keys{"黃鑰匙（一點）","藍鑰匙（二點）","紅鑰匙（三點）"};
            const auto& gate = *f.tower;
            message = std::format("魔塔第 {} 層   ·   {}   ·   {}", gate.seal.floor, gate.seal.name,
                gate.hasKey() ? "回到門前開鎖" : std::format("取{}", keys[gate.seal.color]));
        }
        else if (game_.hasCustomNotice())
            message = game_.customNotice();
        else if (const auto notice = game_.notice(); notice != Notice::None)
        {
            constexpr std::array notices{"", "破陣成功，獲得寶匣", "試煉時間已盡",
                "夢主現身", "雪蓮護命，重回戰場", "武學與內功融會貫通", "珍寶入手",
                "歇腳回復四分之一生命，吸取全場玉露", "已臻圓滿，折為 8 點基礎悟性", "百尺竿頭，本局傷害 +5%",
                "碑上刻有路引，循青色標記前往藏卷閣", "守卷人現身   ·   擊敗他奪回殘卷", "尋回天書殘卷，結算後可在選單攜帶",
                "截路陣將至，向兩側閃避", "擊破強敵，基礎悟性 +8", "踏中鐘印，尋找下一道印記",
                "拾得山河圖   ·   小地圖已開啟", "取得歸雁令   ·   可在行裝寄回一件裝備", "驛使相助   ·   本局多寄一件",
                "取得尋龍羅盤   ·   探明近處的藏兵閣與歸雁驛", "無名祠已現   ·   循粉色標記入祠", "悟得兩式祕傳，結算後永久保留",
                "裝備已穿戴   ·   可在行裝查看", "淬鍊完成，裝備品級提升", "已交付驛使，結算後入庫", "招式分支已選定", "領悟新特質",
                "天書破裂   ·   各路群俠湧入秘境", "",
                "佛山第一戰   ·   鳳府家丁衝鋒致命，用回鋒還招！",
                "削弱補丁生效   ·   四名家丁的衝鋒威力恢復正常",
                "佛山封神   ·   鳳府家丁盡退，獲得裝備",
                "孔八拉淬兵，林廚子製藥   ·   回滿生命，吸取全場玉露", "", ""};
            static_assert(notices.size() == id(Notice::Ambush));
            if (notice >= Notice::Ambush)
            {
                const auto& sect = Sects[id(game_.announcedSect())];
                if (notice == Notice::Elite) message = std::format("{}   ·   {}領陣，擊破可得寶匣", sect.name, sect.elite.name);
                else if (notice == Notice::Champion) message = std::format("{}   ·   {}現身", sect.name, sect.champion.name);
                else message = std::format("{}合圍   ·   {}", sect.name, sect.drill().tactic);
            }
            else if (notice == Notice::FengGuards && f.fengShielded())
                message = "佛山第一戰   ·   護體接招，再用回鋒擊中家丁，破除四人護體！";
            else if (notice == Notice::HiddenFight || notice == Notice::HiddenVictory)
            {
                const auto& secret = HiddenFights[id(f.expedition.stage)];
                message = notice == Notice::HiddenFight ? std::format("{}   ·   {}", secret.foe.name, secret.hint) :
                    std::format("{}   ·   擊破{}，獲得裝備", Feats[id(secret.feat)].name, secret.foe.name);
            }
            else if (notice == Notice::Page && *Pages[id(f.expedition.stage)].signature)
                message = std::format("尋回天書殘卷   ·   卷末署名「{}」", Pages[id(f.expedition.stage)].signature);
            else message = notice == Notice::ArtifactClue ? artifactHint(game_) : notices[id(notice)];
        }
        else if (!game_.canVisitPost() && lengthSquared(f.player.position-f.world.post().position) < 120*120)
            message = artifactHint(game_);
        else if (f.player.held != Counter::Count && !f.returns && f.player.borrowedThisDash && f.player.dashDelay)
            message = std::format("借得「{}」   ·   {}", Counters[id(f.player.held)].name,
                input_ == Input::Gamepad ? "按西鍵還招" : input_ == Input::Touch ? "點選右下角還招" : "按 Q 或點選還招");
        else if (hintUntil_ > f.frame && f.player.held == Counter::Count) message = "以輕功穿過敵人或暗器，借來一招";
        else if (f.frame < ticks(4)) message = "自動出招   ·   拾取玉露升級";
        else if (f.frame < ticks(8)) message = artifactHint(game_);
        if (!message.empty())
        {
            const int maxTextW = 516;
            const int singleW = displayTextAdvance(message, 17);
            if (singleW <= maxTextW)
            {
                const int w = singleW + 44;
                const UiRect box{640 - w / 2, 657, w, 38};
                panel(box, Backdrop);
                centered(message, 17, box, ink);
            }
            else
            {
                const int w = maxTextW + 44;
                const UiRect box{640 - w / 2, 635, w, 60};
                panel(box, Backdrop);
                label(message, 16, box.x + 22, box.y + 10, ink, maxTextW, 2, 4);
            }
        }
        if (stick_)
        {
            const auto delta = pointer_ - origin_;
            const float scale = 48.f / std::max(48.f, pointer_.distanceTo(origin_));
            outline({int(origin_.x) - 55, int(origin_.y) - 55, 110, 110}, gold, 55);
            const int x = int(origin_.x + delta.x * scale), y = int(origin_.y + delta.y * scale);
            UIRenderer::getInstance()->fillRoundedRect(gold, x - 16, y - 16, 32, 32, 16);
        }
        if (manualAim_ && !stick_ && pointerOver())
        {
            const auto c = PointerInput::instance().logicalPointerUiPosition();
            auto* ui = UIRenderer::getInstance();
            outline({int(c.x) - 11, int(c.y) - 11, 22, 22}, gold, 11);
            ui->fillColor(gold, int(c.x) - 2, int(c.y) - 2, 4, 4);
        }
        workMs_ = simulationMs_ + (Engine::getTicks() - drawStart_);
    }
};
}

UiTask<> play(UiFlow& ui, Game& game, const Assets& assets, FrameBudget& budget)
{
    Arena arena(game, assets, budget);
    arena.updateMusic(0);
    while (game.outcome() == Outcome::Playing)
    {
        auto reason = co_await ui.run(arena, arena.simulate(ui));
        if (reason == Break::Finished) break;
        auto background = ui.openWithoutInput(arena);
        if (reason == Break::Pack) co_await inspectPack(ui, game);
        else if (reason == Break::Map) co_await arena.map(ui);
        else if (reason == Break::Effects) co_await inspectBattle(ui, game, true);
        else if (reason == Break::Progress) co_await inspectExpedition(ui, game);
        else if (reason == Break::Kit) co_await inspectKit(ui, game.fight(), {Section::Arts, id(arena.selectedArt())});
        else if (reason == Break::Pause) co_await pauseRun(ui, game, budget);
        while (game.outcome() == Outcome::Playing && game.offer())
        {
            co_await chooseReward(ui, game, budget);
            if (game.outcome() != Outcome::Playing) break;
            playChessUpgradeSound();
        }
    }
    if (game.outcome() != Outcome::Retreat) co_await arena.showOutcome(ui);
}
} // namespace KysChess::Swarm
