#include "ChessReplayScreen.h"

#include "BattleSceneHades.h"
#include "BattleStatsView.h"
#include "Button.h"
#include "ChessApplicationSessionHost.h"
#include "ChessAutomaticAdvanceResult.h"
#include "ChessBattleAnalysis.h"
#include "ChessBattleOverview.h"
#include "ChessBattlePlanner.h"
#include "ChessContentLoader.h"
#include "ChessGuiBattleFlow.h"
#include "ChessModHook.h"
#include "ChessPreparationModel.h"
#include "ChessReplayTimeline.h"
#include "ChessSelectionScreen.h"
#include "GameSave.h"
#include "GameUtil.h"
#include "Utf8Path.h"
#include "Save.h"
#include "SubScene.h"
#include "SystemSettings.h"
#include <cmath>
#include <format>

namespace KysChess
{
namespace
{
using namespace ChessUiStyle;
using Action = ChessActionType;

struct Verification : UiScreen<bool>
{
    ChessReplayTimeline& timeline;
    explicit Verification(ChessReplayTimeline& timeline) : UiScreen(UiLayer::Dialog), timeline(timeline)
    {
        onBack(resultAction(false));
        auto* cancel = addChild<Button>("取消驗證", UiRect{550, 400, 180, 44});
        cancel->onClick(backAction());
        cancel->focus();
    }

    UiTask<> run(UiFlow& ui)
    {
        while (timeline.verifying())
        {
            co_await ui.nextDisplayFrame();
            timeline.advanceVerification();
        }
        complete(true);
    }

    void draw() override
    {
        popupSurface({352, 256, 576, 212});
        const int done = std::max(0, timeline.verified());
        controlLabel({368, 280, 544, 44}, std::format("正在驗證重播　{} / {} 步", done, timeline.count()), 24, gold);
        panel(400, 350, 480, 10, scrollRail);
        if (done) panel(400, 350, 480 * done / timeline.count(), 10, gold);
    }
};

struct SeekBar : UiRegion
{
    const ChessReplayTimeline& timeline;
    std::function<void(int)> seek;
    std::function<void()> pause;
    std::optional<int> preview;
    int position{};

    explicit SeekBar(const ChessReplayTimeline& data) : UiRegion({532, 660, 412, 44}), timeline(data)
    {
        setPointerBehavior(PointerBehavior::Gesture);
        setEnabled(data.count() > 0);
    }

    PointerResult onPointerEvent(const PointerEvent& e) override
    {
        using enum PointerPhase;
        if (e.phase == Cancel)
        {
            preview.reset();
            return PointerResult::Handled;
        }
        const bool down = e.phase == ButtonDown && e.button == SDL_BUTTON_LEFT;
        if (!down && !preview) return PointerResult::Ignored;
        if (down) pause();
        const auto r = bounds();
        preview = int(std::lround(std::clamp((e.uiPosition.x - r.x - 8) / (r.w - 16), 0.f, 1.f) * timeline.count()));
        if (e.phase == ButtonUp) seek(*std::exchange(preview, {}));
        return down ? PointerResult::Captured : PointerResult::Handled;
    }

    void draw() override
    {
        const auto r = bounds();
        const auto x = [&](int k) { return r.x + 8 + (r.w - 16) * k / std::max(1, timeline.count()); };
        const int k = preview.value_or(position);
        panel(x(0), r.y + 19, r.w - 16, 6, scrollRail);
        if (x(k) > x(0)) panel(x(0), r.y + 19, x(k) - x(0), 6, gold);
        for (int chapter : timeline.chapters()) panel(x(chapter), r.y + 15, 2, 14, muted);
        panel(x(k) - 7, r.y + 12, 14, 20, preview ? context : gold);
        if (preview)
        {
            popupSurface({r.x, 596, r.w, 54});
            label(std::format("第 {} 步　{}", k, timeline.step(k).description), 17, r.x + 12, 614, ink, r.w - 24);
        }
    }
};

bool isChoice(const ChessAction& action)
{
    using enum ChessActionType;
    const auto type = action.type;
    if (type == ChooseReward) return !action.rewardId.starts_with("solo:");
    return type == ChooseMap || type == BuyLegendaryEquipment
        || type == AddBan || type == SetContinueShopRole || type == SkipForcedBans || type == StartChallenge;
}

// Build the very same alternatives as the live menus, with the original choice
// tracked separately from the viewer's inspection selection.
struct Options
{
    ChessSelection menu;
    int picked = -1;

    Options(const ChessGameSession& before, const ChessAction* recorded)
    {
        // A partial save can stop at an opening or other pending decision.
        // In that case there is no recorded selection to mark.
        const auto& state = before.state();
        const auto type = recorded ? recorded->type : state.preparedBattle ? Action::ChooseMap
            : state.pendingRewards.front().kind == ChessRewardKind::ForcedBan ? Action::AddBan : Action::ChooseReward;
        int id = -1;
        std::string key;
        using enum ChessActionType;
        switch (type)
        {
        case ChooseReward:
        {
            if (recorded && recorded->rewardId.starts_with("learn:"))
            {
                menu = chessRecordedLessonSelection(before, recorded->rewardId);
                key = recorded->rewardId;
                break;
            }
            auto reward = chessRewardMenu(before);
            menu = std::move(reward.selection);
            if (!reward.alternate.empty())
                menu.cards.push_back({.title = menu.backLabel, .key = reward.alternate});
            if (recorded) key = recorded->rewardId;
            break;
        }
        case ChooseMap:
            menu = chessMapSelection(before.content(), before.state().preparedBattle->mapCandidates);
            if (recorded) id = recorded->mapId;
            break;
        case BuyLegendaryEquipment:
            menu = chessLegendarySelection(before);
            id = recorded->itemId;
            break;
        case SetContinueShopRole:
        case AddBan:
        case SkipForcedBans:
            menu = chessBanSelection(before);
            if (before.state().phase == ChessSessionPhase::RewardChoice)
                menu.cards.push_back({.title = menu.backLabel, .key = "skip"});
            if (type == SkipForcedBans) key = "skip";
            else if (recorded) id = recorded->roleId;
            break;
        case StartChallenge:
            menu = chessChallengeSelection(before);
            key = recorded->challengeName;
            break;
        default: std::unreachable();
        }
        if (!recorded) return;
        for (int i = 0; i < int(menu.cards.size()); ++i)
        {
            const auto& item = menu.cards[i];
            if (key.empty() ? item.choiceId == id : item.key == key) picked = i;
        }
    }
};

class Viewer final : public UiScreen<bool>
{
public:
    Viewer(ChessReplayTimeline& timeline, bool automaticSlot);
    UiTask<> playback(UiFlow& ui);
    std::string error;

private:
    enum class Stage { Board, Options, Formation, Report };
    void draw() override;
    bool onNavigate(UiNavigation nav) override;
    void drawTopmostOverlay() override { drawHoverPreview(); }
    void drawBoard();
    void drawOptions();
    void drawFight();
    void drawHistory();
    void inspect(ChessSelectionItem card);
    void inspectUnit(int index);
    void showHistory();
    void selectOption(int index);
    void display(int boundary, int decision, bool animate = false, bool pending = false);
    void seek(int k);
    void pause();
    void toggle();
    void syncControls();
    void setBoard(const std::map<int, UiRect>& previous);
    std::map<int, UiRect> frames() const;
    UiTask<> takeover(UiFlow ui, bool reconsider = false);
    UiTask<> watch(UiFlow ui, int k);
    UiTask<> fullReport(UiFlow ui);
    void fail(std::string message);
    const ReplayStep& row() const { return timeline_.step(selected_); }
    const ChessAction* action() const { return selected_ ? &timeline_.decision(selected_).action : nullptr; }
    const ChessSessionState& state() const { return current_->state(); }
    const ChessGameContent& content() const { return current_->content(); }

    ChessReplayTimeline& timeline_;
    bool automaticSlot_;
    std::unique_ptr<ChessGameSession> current_, before_;
    int position_{}, selected_{};
    bool playing_{}, autoSkip_{}, inspecting_{};
    double elapsed_{};
    static constexpr std::array<double, 5> speeds{0.5, 1, 2, 4, 8};
    int speed_ = 1;
    Stage stage_ = Stage::Board;
    std::optional<Options> options_;
    int inspectedOption_ = -1;
    std::optional<ChessPreparedBattleAnalysis> formation_;
    ChessPreparationRosterOrder roster_;
    const std::vector<int>& deployedSlots() const
    {
        return action() && action()->type == Action::SetFormation ? state().formationSlots : roster_.deployed;
    }
    int capacity_{};
    std::string combos_;
    std::string enemies_;
    std::map<int, ChessPreparationCardMotion> motions_;
    std::vector<int> highlighted_;
    UiGrid *team_, *bench_, *shop_, *choices_, *history_, *units_;
    ChessInspectorBody* details_;
    Button *play_, *speedButton_, *auto_, *take_, *previous_, *next_, *prevChapter_, *nextChapter_;
    Button *showBefore_, *showAfter_, *historyButton_, *battle_, *report_, *reconsider_, *pending_;
    SeekBar* slider_;
};

Viewer::Viewer(ChessReplayTimeline& timeline, bool automaticSlot)
    : timeline_(timeline), automaticSlot_(automaticSlot)
{
    setFocusNavigation(UiFocusDirection::Spatial);
    onBack([this] {
        if (inspecting_) showHistory();
        else complete(false);
    });
    onShortcut(SDLK_SPACE, [this] { toggle(); });
    auto button = [this](UiRect frame, std::string caption, UiAction action, bool primary = false) {
        auto* control = addChild<Button>(std::move(caption), frame, 18, primary);
        control->onClick(std::move(action));
        return control;
    };
    take_ = button({964, 16, 178, 44}, "接手…", [this](UiFlow ui) { return takeover(ui); });
    reconsider_ = button({690, 80, 190, 44}, "從選擇前接手…", [this](UiFlow ui) { return takeover(ui, true); });
    pending_ = button({1120, 74, 130, 36}, "待選獎勵", [this] {
        pause();
        display(position_, position_, false, !options_ || options_->picked >= 0);
    });
    button({1150, 16, 106, 44}, "離開重播", resultAction(false));
    prevChapter_ = button({24, 660, 76, 44}, "上一戰", [this] { seek(timeline_.jump(position_, -1)); });
    previous_ = button({104, 660, 88, 44}, "上一步", [this] { seek(position_ - 1); });
    play_ = button({196, 660, 88, 44}, "播放", [this] { toggle(); }, true);
    next_ = button({288, 660, 88, 44}, "下一步", [this] { seek(position_ + 1); });
    nextChapter_ = button({380, 660, 76, 44}, "下一戰", [this] { seek(timeline_.jump(position_, 1)); });
    speedButton_ = button({460, 660, 64, 44}, "1×", [this] {
        speed_ = (speed_ + 1) % int(speeds.size());
        speedButton_->text = std::format("{}×", speeds[speed_]);
    });
    auto_ = button({1104, 660, 152, 44}, "自動跳戰", [this] { autoSkip_ = !autoSkip_; syncControls(); });
    showBefore_ = button({920, 209, 158, 44}, "操作前", [this] { pause(); display(selected_ - 1, selected_); });
    showAfter_ = button({1086, 209, 164, 44}, "操作後", [this] { seek(selected_); });
    historyButton_ = button({920, 588, 330, 44}, "返回決策紀錄", [this] { showHistory(); });
    battle_ = button({584, 80, 140, 44}, "重播本戰", [this](UiFlow ui) {
        pause();
        return watch(ui, stage_ == Stage::Report ? selected_ : position_ + 1);
    });
    report_ = button({736, 80, 150, 44}, "詳細戰報", [this](UiFlow ui) { return fullReport(ui); });
    history_ = addChild<UiGrid>([this](int k) { seek(k); });
    history_->layoutChoices({920, 300, 310, 332}, timeline.count() + 1, 46, 1, {0, 2});
    details_ = addChild<ChessInspectorBody>();
    choices_ = addChild<UiGrid>([this](int i) { selectOption(i); });
    units_ = addChild<UiGrid>([this](int i) { inspectUnit(i); });
    team_ = addChild<UiGrid>([this](int i) {
        const auto& slots = deployedSlots();
        if (i < int(slots.size()) && slots[i] >= 0)
            inspect({.character = chessLineupCharacter(*current_, slots[i])});
    });
    bench_ = addChild<UiGrid>([this](int i) { inspect({.character = chessLineupCharacter(*current_, roster_.bench[i])}); });
    shop_ = addChild<UiGrid>([this](int i) {
        const auto role = state().shop[i].roleId;
        if (role >= 0) inspect(chessRoleCard(content(), state(), role, 1, -1, ChessCharacterContext::Shop));
    });
    slider_ = addChild<SeekBar>(timeline);
    slider_->pause = [this] { pause(); };
    slider_->seek = [this](int k) { seek(k); };
    onOpen([this] { seek(0); play_->focus(); });
}

bool Viewer::onNavigate(UiNavigation nav)
{
    if (nav.dx())
    {
        seek(SDL_GetModState() & SDL_KMOD_SHIFT ? timeline_.jump(position_, nav.dx()) : position_ + nav.dx());
        return true;
    }
    if (nav.action == UiNavigation::First || nav.action == UiNavigation::Last)
    {
        seek(nav.action == UiNavigation::First ? 0 : timeline_.count());
        return true;
    }
    if (nav.isPage()) return (inspecting_ ? static_cast<UiScrollArea*>(details_) : history_)->scroll(nav);
    return false;
}

void Viewer::syncControls()
{
    const bool end = position_ == timeline_.count();
    play_->text = playing_ ? "暫停" : end ? "重頭播" : "播放";
    play_->setEnabled(timeline_.count() != 0);
    previous_->setEnabled(position_ > 0);
    prevChapter_->setEnabled(position_ > 0);
    next_->setEnabled(!end);
    nextChapter_->setEnabled(!end);
    auto_->text = autoSkip_ ? "自動跳戰 · 開" : "自動跳戰 · 關";
    auto_->selected = autoSkip_;
    slider_->position = position_;
    showBefore_->setEnabled(selected_ > 0 && position_ == selected_);
    showAfter_->setEnabled(position_ != selected_);
    showBefore_->selected = position_ != selected_;
    showAfter_->selected = position_ == selected_;
    const bool report = stage_ == Stage::Report;
    const bool readyToFight = !end && state().preparedBattle && timeline_.step(position_ + 1).battle;
    battle_->setVisible(report || readyToFight);
    battle_->setFrame({stage_ == Stage::Options ? 540 : 584, 80, 140, 44});
    battle_->text = report ? "重播本戰" : "觀看本戰";
    report_->setVisible(report);
    take_->setVisible(state().phase != ChessSessionPhase::Complete);
    const bool choice = options_ && options_->picked >= 0;
    take_->text = choice && position_ < selected_ ? "從選擇前接手…" : "接手…";
    reconsider_->setVisible(choice && before_);
    const bool map = state().preparedBattle && state().preparedBattle->chosenMapId < 0;
    pending_->setVisible(end && selected_ > 0 && position_ == selected_ &&
        (map || state().phase == ChessSessionPhase::RewardChoice));
    pending_->text = options_ && !choice ? "返回本步" : map ? "待選戰場" : "待選獎勵";
}

void Viewer::pause()
{
    playing_ = false;
    if (current_) syncControls();
}

void Viewer::toggle()
{
    if (playing_) return pause();
    if (position_ == timeline_.count()) seek(0);
    if (!current_ || !timeline_.count()) return;
    showHistory();
    playing_ = true;
    syncControls();
}

void Viewer::seek(int k)
{
    pause();
    k = std::clamp(k, 0, timeline_.count());
    display(k, k);
}

void Viewer::fail(std::string message)
{
    error = std::move(message);
    playing_ = false;
    complete(false);
}

void Viewer::display(int boundary, int decision, bool animate, bool pending)
{
    const auto previous = animate && stage_ == Stage::Board ? frames() : std::map<int, UiRect>{};
    options_.reset();
    formation_.reset();
    motions_.clear();
    highlighted_.clear();
    before_.reset();
    elapsed_ = 0;
    position_ = boundary;
    selected_ = decision;
    current_ = timeline_.restore(boundary);
    if (!current_) return fail("無法還原此步棋局。");
    const auto* move = action();
    const bool before = position_ < selected_;
    if (!before && !pending && move && isChoice(*move))
    {
        before_ = timeline_.restore(selected_ - 1);
        if (!before_) return fail("無法還原操作前的棋局。");
    }
    inspectedOption_ = -1;
    if (pending || (!move && state().phase == ChessSessionPhase::RewardChoice) || (move && isChoice(*move)))
    {
        options_.emplace(before_ ? *before_ : *current_, pending ? nullptr : move);
        stage_ = Stage::Options;
        choices_->layoutChoices({32, 146, 830, 486}, int(options_->menu.cards.size()), 82, 1, {0, 6});
        choices_->scrollBy({0, -choices_->offset().y});
        if (options_->picked >= 0) choices_->reveal(options_->picked);
    }
    else if (row().battle && !before)
    {
        stage_ = Stage::Report;
        const auto& summary = row().battle->summary;
        units_->layoutChoices({32, 174, 830, 458}, int(summary.allies.size() + summary.enemies.size()), 44);
    }
    else if (state().preparedBattle)
    {
        stage_ = Stage::Formation;
        formation_ = projectPreparedChessBattle(*state().preparedBattle, content());
        units_->layoutChoices({32, 174, 830, 458}, int(formation_->units.size()), 44);
    }
    else
    {
        stage_ = Stage::Board;
        setBoard(previous);
    }
    if (stage_ == Stage::Formation || stage_ == Stage::Report) units_->scrollBy({0, -units_->offset().y});
    team_->setVisible(stage_ == Stage::Board);
    bench_->setVisible(stage_ == Stage::Board);
    shop_->setVisible(stage_ == Stage::Board);
    choices_->setVisible(stage_ == Stage::Options);
    units_->setVisible(stage_ == Stage::Formation || stage_ == Stage::Report);
    showHistory();
    history_->reveal(selected_);
    syncControls();
    if (animate && row().upgrade) playChessUpgradeSound();
}

std::map<int, UiRect> Viewer::frames() const
{
    std::map<int, UiRect> result;
    const auto collect = [&](UiGrid* grid, const std::vector<int>& pieces) {
        for (int i = grid->firstVisible(); i < std::min(grid->endVisible(), int(pieces.size())); ++i)
            if (pieces[i] >= 0) result.emplace(pieces[i], grid->itemFrame(i));
    };
    collect(team_, deployedSlots());
    collect(bench_, roster_.bench);
    if (action() && action()->type == Action::BuyShopSlot)
        result.emplace(-1, shop_->itemFrame(action()->shopSlot));
    return result;
}

void Viewer::setBoard(const std::map<int, UiRect>& previous)
{
    roster_ = {};
    roster_.reconcile(state());
    enemies_.clear();
    capacity_ = ChessManagementRules::maximumDeployment(state(), content());
    combos_.clear();
    for (const auto& combo : chessPreparationCombos(state(), content()))
    {
        if (combo.progress.active) combos_ += std::format("　{} {}", combo.definition->name, chessCompactComboCount(combo.progress));
    }
    const int slots = std::max(int(deployedSlots().size()), capacity_);
    team_->layoutChoices({28, 124, 842, 186}, slots, 94, slots > 10 ? 6 : 5, {6, 6});
    bench_->layoutChoices({28, 366, 842, 80}, int(roster_.bench.size()), 80, 9, {6, 0});
    const int offers = int(state().shop.size());
    shop_->layoutChoices({28, 514, 842, 122}, offers, 122, std::clamp(offers, 1, 6), {6, 0});
    if (!action()) return;
    const auto& move = *action();
    if (move.type == Action::RerollEnemySeed)
    {
        enemies_ = "下戰敵軍";
        for (int role : ChessBattlePlanner::previewCampaignEnemyRoles(state(), content(), current_->random()))
            enemies_ += "　" + content().role(role)->Name;
    }
    highlighted_ = row().affected;
    if (move.type == Action::SellChess) highlighted_.push_back(move.chessInstanceId);
    if (move.type == Action::Equip)
    {
        const auto* item = equipmentInstance(state(), move.equipmentInstanceId);
        if (item && item->assignedChessInstanceId >= 0) highlighted_.push_back(item->assignedChessInstanceId);
    }
    if (move.type == Action::BuyShopSlot) shop_->reveal(move.shopSlot);
    if (move.type == Action::SetDeployment || move.type == Action::SetFormation)
    {
        auto other = timeline_.restore(position_ == selected_ ? position_ - 1 : selected_);
        if (other)
            for (int i = 0; i < kChessFormationSlotCount; ++i)
                if (state().formationSlots[i] != other->state().formationSlots[i])
                {
                    highlighted_.push_back(state().formationSlots[i]);
                    highlighted_.push_back(other->state().formationSlots[i]);
                }
    }
    for (int id : highlighted_)
    {
        const auto found = std::ranges::find(roster_.bench, id);
        if (found != roster_.bench.end()) bench_->reveal(int(found - roster_.bench.begin()));
    }
    if (previous.empty()) return;
    for (const auto& [id, dest] : frames())
    {
        if (id < 0) continue;
        auto origin = previous.find(id);
        if (origin == previous.end() && move.type == Action::BuyShopSlot && std::ranges::contains(highlighted_, id))
            origin = previous.find(-1);
        if (origin != previous.end() && (origin->second.x != dest.x || origin->second.y != dest.y))
            motions_[id] = {origin->second, dest, 0};
    }
}

void Viewer::showHistory()
{
    inspecting_ = false;
    inspectedOption_ = -1;
    details_->setVisible(false);
    historyButton_->setVisible(false);
    history_->setVisible(true);
}

void Viewer::inspect(ChessSelectionItem card)
{
    pause();
    inspecting_ = true;
    history_->setVisible(false);
    historyButton_->setVisible(true);
    card.prepareOverview();
    std::vector<PanelTextSourceRow> rows;
    const auto add = [&](std::string text, PanelTextTone tone = PanelTextTone::Body) {
        if (!text.empty()) rows.push_back({.text = std::move(text), .spacingAfter = 7, .tone = tone});
    };
    if (card.character)
    {
        const auto& hero = *card.character;
        add(std::format("{}　{}", hero.name, chessStars(hero.star)), PanelTextTone::Heading);
        add(hero.context);
        const auto& s = hero.stats;
        add(std::format("生命 {}　內力 {}\n攻擊 {}　防禦 {}　輕功 {}", s.maxHp, s.maxMp, s.attack, s.defence, s.speed));
        const auto section = [&](const auto& entries) {
            for (const auto& entry : entries)
            {
                add(entry.title + "　" + entry.value, PanelTextTone::Context);
                rows.insert(rows.end(), entry.details.begin(), entry.details.end());
            }
        };
        section(hero.equipment);
        section(hero.abilities);
        section(hero.synergies);
    }
    else
    {
        add(card.title, PanelTextTone::Heading);
        add(card.subtitle);
    }
    add(card.summary);
    for (const auto& [name, value] : card.facts) add(name + "　" + value);
    rows.insert(rows.end(), card.effectRows.begin(), card.effectRows.end());
    for (const auto& column : card.overview)
        for (const auto& item : column.rows) add(item.text + " " + item.detail.text);
    details_->setText({922, 272, 324, 302}, rows, 18);
    details_->scrollBy({0, -details_->offset().y});
}

void Viewer::selectOption(int index)
{
    inspectedOption_ = index;
    inspect(options_->menu.cards[index]);
}

void Viewer::inspectUnit(int index)
{
    if (formation_)
    {
        if (!formation_->combatInitialized && formation_->identity.chosenMapId >= 0)
            formation_ = analyzePreparedChessBattle(*state().preparedBattle, content(), state().options.battleFrameLimit);
        const auto& unit = formation_->units[index];
        if (formation_->combatInitialized)
            inspect({.character = buildChessBattleCharacterPresentation(content(), unit,
                unit.team == 0 ? formation_->allySynergies : formation_->enemySynergies)});
        else inspect(chessRoleCard(content(), state(), unit.roleId, unit.star));
        return;
    }
    const auto& summary = row().battle->summary;
    const int n = int(summary.allies.size());
    const auto& unit = index < n ? summary.allies[index] : summary.enemies[index - n];
    inspect({.title = unit.identity.name, .subtitle = unit.skillNames,
        .summary = std::format("生命 {} / {}\n攻擊 {}　防禦 {}　輕功 {}", unit.hpRemaining, unit.maxHpRemaining,
            unit.attack, unit.defence, unit.speed)});
}

void Viewer::drawBoard()
{
    panel(16, 70, 882, 250);
    panel(16, 328, 882, 126);
    panel(16, 462, 882, 186);
    label(std::format("出戰　{} / {}", roster_.deployed.size(), capacity_), 21, 30, 86, gold);
    label(combos_, 16, 202, 89, ink, 660);
    label(std::format("候補　{}", roster_.bench.size()), 20, 30, 338, gold);
    label("商店", 21, 30, 477, gold);
    const auto* move = action();
    if (!enemies_.empty()) label(enemies_, 16, 104, 480, context, 610);
    if (move && move->type == Action::SetPositionSwapEnabled)
        label(state().options.positionSwapEnabled ? "戰前換位已開啟" : "戰前換位已關閉", 18, 596, 338, context);
    const UiRect shopState{720, 468, 160, 40};
    controlLabel(shopState, state().shopLocked ? "已鎖定" : "未鎖定", 18,
        state().shopLocked ? gold : muted, Icon::Lock);
    if (move && move->type == Action::SetShopLocked) attentionOutline(shopState, context);
    if (move && move->type == Action::RefreshShop) attentionOutline({20, 466, 874, 178}, context);
    const auto drawPiece = [&](int id, UiRect frame, bool compact, ControlState control) {
        const auto& piece = state().roster.at(id);
        const auto* role = content().role(piece.roleId);
        const bool active = std::ranges::contains(highlighted_, id);
        controlSurface(frame, control);
        const int portrait = std::min(frame.h - 22, compact ? 53 : 60);
        asset("head", role->HeadID, {frame.x + (compact ? (frame.w - portrait) / 2 : 2), frame.y + 3, portrait, portrait});
        const auto color = chessPieceTierColor(content().effectiveTier(piece.roleId, state().backboneConvertedRoleId));
        if (compact) controlLabel({frame.x, frame.y + 55, frame.w, 22}, role->Name, 15, color);
        else
        {
            label(role->Name, 17, frame.x + 64, frame.y + 15, color, frame.w - 66);
            label(chessStars(piece.star), 15, frame.x + 64, frame.y + 42, gold, frame.w - 66);
            int x = frame.x + 5;
            for (int item : {piece.weaponInstanceId, piece.armorInstanceId})
            {
                if (const auto* gear = equipmentInstance(state(), item))
                {
                    asset("item", content().itemIconId(gear->itemId), {x, frame.y + 60, 24, 24});
                    x += 28;
                }
            }
        }
        if (active) attentionOutline(frame, row().upgrade && position_ == selected_ ? gold : context);
    };
    const auto drawRoster = [&](UiGrid& grid, const auto& ids, bool compact) {
        grid.drawItems(-1, [&](int i, UiRect frame, ControlState control) {
            if (i >= int(ids.size()) || ids[i] < 0)
            {
                panel(frame, quietFill);
                if (move && move->type == Action::SetFormation)
                    controlLabel(frame, std::format("第 {} 格", i + 1), 16, muted);
                return;
            }
            if (auto it = motions_.find(ids[i]); it != motions_.end() && it->second.active(elapsed_)) return;
            drawPiece(ids[i], frame, compact, control);
        });
    };
    drawRoster(*team_, deployedSlots(), false);
    drawRoster(*bench_, roster_.bench, true);
    shop_->drawItems(-1, [&](int i, UiRect frame, ControlState control) {
        controlSurface(frame, control);
        const auto& offer = state().shop[i];
        if (offer.roleId < 0) controlLabel(frame, "已招募", 17, muted);
        else
        {
            const auto* role = content().role(offer.roleId);
            asset("head", role->HeadID, {frame.x + frame.w / 2 - 34, frame.y + 2, 68, 68});
            controlLabel({frame.x, frame.y + 69, frame.w, 24}, role->Name, 18, chessPieceTierColor(offer.tier));
            controlLabel({frame.x, frame.y + 94, frame.w, 24},
                std::format("{} 金", ChessManagementRules::pieceValue(state(), content(), role->ID, 1)), 16, gold);
        }
        if (move && move->type == Action::BuyShopSlot && move->shopSlot == i)
            attentionOutline(frame, context);
    });
    for (const auto& [id, motion] : motions_)
        if (motion.active(elapsed_)) drawPiece(id, motion.frame(elapsed_), motion.to.w < 110, {});
}

void Viewer::drawOptions()
{
    const auto& menu = options_->menu;
    label(menu.title, 22, 34, 87, gold, 490);
    label(options_->picked < 0 ? "尚未選擇 · 點選可檢視，接手後即可選擇" : "點選可比較其他選項，重播中的選擇不會改變", 16, 34, 119, muted);
    choices_->drawItems(inspectedOption_, [&](int i, UiRect frame, ControlState control) {
        const auto& card = menu.cards[i];
        const bool chosen = i == options_->picked;
        control.selected = chosen;
        controlSurface(frame, control);
        if (card.image.id >= 0) asset(card.image.group, card.image.id, {frame.x + 8, frame.y + 6, 64, 64});
        label(card.title, 20, frame.x + 88, frame.y + 12, card.accent, 480);
        label(card.subtitle.empty() ? card.summary : card.subtitle, 16, frame.x + 88, frame.y + 43, ink, 560);
        if (chosen) controlLabel({frame.x + frame.w - 154, frame.y, 150, frame.h}, "原局選擇", 17, gold, Icon::BookmarkFilled);
        else label(card.badge, 16, frame.x + frame.w - 145, frame.y + 28, muted, 140);
        if (i == inspectedOption_ || (inspectedOption_ < 0 && chosen && position_ < selected_))
            attentionOutline(frame, context);
    });
}

void Viewer::drawFight()
{
    const auto& report = row().battle;
    const bool setup = stage_ == Stage::Formation;
    const auto heading = setup ? "戰前總覽　" + formation_->identity.chosenMapName
        : std::format("{}　·　{} 幀", chessBattleOutcomeDescription(report->summary.outcome), report->report.battleEndFrame());
    label(heading, 22, 32, 91, gold, 540);
    label("隊伍　　　棋子", 16, 42, 144, muted);
    label(setup ? "站位　　　　　武器　　　　　　　　防具" : "剩餘生命　　　　輸出　　　　承傷　　　　治療　　　擊殺",
        16, 300, 144, muted);
    units_->drawItems(-1, [&](int i, UiRect frame, ControlState control) {
        const int y = frame.y + 13;
        controlSurface(frame, control);
        auto name = [&](int side, int head, std::string text, int star) {
            label(side ? "敵方" : "我方", 17, 42, y, side ? negative : positive);
            asset("head", head, {100, frame.y + 2, 40, 40});
            label(text + " " + chessStars(star), 16, 148, y, ink, 146);
        };
        if (setup)
        {
            const auto& unit = formation_->units[i];
            name(unit.team, unit.headId, unit.name, unit.star);
            label(formation_->identity.chosenMapId < 0 ? "待選圖" : std::format("({}, {})", unit.x, unit.y), 16, 300, y, context);
            label(unit.weaponName, 16, 420, y, ink, 175);
            label(unit.armorName, 16, 615, y, ink, 175);
            if (action() && action()->type == Action::SwapPositions &&
                (unit.unitId == action()->chessInstanceId || unit.unitId == action()->targetChessInstanceId))
                attentionOutline(frame, context);
        }
        else
        {
            const auto& summary = report->summary;
            const int n = int(summary.allies.size());
            const auto& unit = i < n ? summary.allies[i] : summary.enemies[i - n];
            name(unit.identity.team, unit.identity.headId, unit.identity.name, unit.star);
            label(unit.dead ? "退場" : std::format("{}/{}", unit.hpRemaining, unit.maxHpRemaining), 16, 300, y, ink, 120);
            if (auto it = report->report.stats().find(unit.identity.battleId); it != report->report.stats().end())
            {
                const auto& stats = it->second;
                label(std::to_string(stats.damageDealt), 16, 428, y, gold);
                label(std::to_string(stats.damageTaken), 16, 524, y, ink);
                label(std::to_string(stats.healingDone), 16, 620, y, positive);
                label(std::to_string(stats.kills), 16, 700, y, ink);
            }
        }
    });
}

void Viewer::drawHistory()
{
    panel(906, 70, 358, 578);
    label(selected_ ? std::format("第 {} 步　·　{}", selected_, position_ < selected_ ? "操作前" : "操作後")
                    : "第 0 步　·　初始局面", 16, 924, 86, context);
    auto caption = row().description;
    if (options_ && options_->picked >= 0 && action()->type != Action::SetContinueShopRole
        && action()->type != Action::AddBan)
        caption = "選擇　" + options_->menu.cards[options_->picked].title;
    label(caption, 20, 924, 116, gold, 318, 2);
    label(position_ < selected_ ? "即將執行" : row().change, 16, 924, 167, ink, 316, 2);
    if (inspecting_) return;
    label("決策紀錄", 18, 924, 267, gold);
    history_->drawItems(selected_, [&](int i, UiRect r, ControlState control) {
        const auto& entry = timeline_.step(i);
        controlSurface(r, control);
        label(std::to_string(i), 15, r.x + 6, r.y + 13, muted, 46);
        label(entry.description, 16, r.x + 54, r.y + 13, entry.battle ? context : ink, r.w - 62);
    });
}

void Viewer::draw()
{
    if (!current_) return;
    panel(0, 0, 1280, 720, {17, 16, 15, 204});
    panel(16, 12, 1248, 52);
    label("重播", 24, 30, 26, gold);
    const auto& s = state();
    const int fight = stage_ == Stage::Report ? timeline_.step(selected_ - 1).fight : s.fight;
    label(std::format("第 {} 關　·　{}　·　{}", std::min(fight + 1, content().balance().totalFights),
        chessDifficultyDisplayName(s.difficulty), chessTalentName(s.talent)), 18, 106, 29, ink, 330);
    label(std::format("{} 金", s.money), 18, 452, 29, gold);
    label(std::format("等級 {}　經驗 {}/{}", s.level + 1, s.experience,
        ChessManagementRules::experienceForNextLevel(s, content())), 18, 564, 29, ink, 196);
    if (action() && action()->type == Action::BuyExp) attentionOutline({552, 17, 210, 42}, context);
    const auto status = position_ == timeline_.count() ?
        (s.phase == ChessSessionPhase::Complete ? "本局結束" : "已到達存檔位置") : playing_ ? "播放中" : "已暫停";
    label(status, 17, 774, 30, context, 180);
    if (stage_ != Stage::Board) panel(16, 70, 882, 578);
    switch (stage_)
    {
    case Stage::Board: drawBoard(); break;
    case Stage::Options: drawOptions(); break;
    case Stage::Formation:
    case Stage::Report: drawFight(); break;
    }
    drawHistory();
    panel(16, 656, 1248, 52);
    controlLabel({942, 660, 160, 44}, std::format("{} / {} 步", position_, timeline_.count()), 16, ink);
}

UiTask<> Viewer::watch(UiFlow ui, int k)
{
    const auto& recorded = timeline_.decision(k);
    for (;;)
    {
        auto session = timeline_.restore(k - 1);
        if (!session) { fail("無法還原戰前局面。"); co_return; }
        BattleAssetPreparation assets(*session, true);
        BattleSceneHades battle(*session, SystemSettings::getInstance()->data().battleSpeed);
        try
        {
            co_await battle.run(ui, assets, &recorded.action, autoSkip_);
        }
        catch (const boost::system::system_error&)
        {
            throw; // Preserve coroutine cancellation.
        }
        catch (const std::runtime_error& exception)
        {
            fail(std::format("無法載入戰場：{}", exception.what()));
            co_return;
        }
        using enum BattleSceneHades::ReplayExit;
        switch (battle.replayExit())
        {
        case Restart: continue;
        case Timeline: seek(k - 1); co_return;
        case AutoSkip: autoSkip_ = true; break;
        case Skip: pause(); break;
        case Finished:
            if (!battle.completedActionResult() || battle.completedActionResult()->evidenceHash != recorded.evidenceHash)
            {
                fail(std::format("第 {} 步戰果與重播不相符。", k));
                co_return;
            }
            break;
        }
        display(k, k);
        co_return;
    }
}

UiTask<> Viewer::fullReport(UiFlow ui)
{
    pause();
    // Verification keeps stats but omits the individual log events.
    auto session = timeline_.restore(position_ - 1);
    if (!session) { fail("無法還原戰前局面。"); co_return; }
    const auto& recorded = timeline_.decision(position_);
    const auto start = session->beginAction(recorded.action);
    assert(start.accepted && start.transitionPending);
    for (;;)
    {
        auto advance = session->advanceAutomatic(128);
        if (advance.completedAction)
        {
            if (advance.completedAction->evidenceHash != recorded.evidenceHash)
            {
                fail("戰報與存檔不相符。");
                co_return;
            }
            break;
        }
        co_await ui.nextDisplayFrame();
    }
    const auto& prepared = *session->lastBattlePrepared();
    BattleStatsView report(row().battle->summary, session->presentationBattleReport(), content(),
        prepared, {state().talent, std::nullopt},
        "重播 · " + chessBattleReportContext(prepared, timeline_.step(position_ - 1).fight),
        ChessPostBattleTipContext::fromState(session->state()));
    co_await ui.run(report);
}

UiTask<> Viewer::takeover(UiFlow ui, bool reconsider)
{
    pause();
    const int k = reconsider ? selected_ - 1 : position_;
    auto& session = reconsider ? *before_ : *current_;
    std::string description;
    if (reconsider || (options_ && position_ < selected_)) description = "將由你重新選擇。";
    else if (session.state().phase == ChessSessionPhase::RewardChoice) description = "將由你選擇獎勵。";
    else if (session.state().preparedBattle) description = "將從戰前準備繼續。";
    if (ui.location()) description += "目前尚未儲存的進度將會失去。";
    description += automaticSlot_ ? "繼續遊玩可能會覆蓋此自動檔。" : "接手後將照常自動存檔。";
    if (!co_await confirmChessAction(ui, {.title = std::format("結束重播，從第 {} 步後接手？", k),
        .accept = "結束重播並接手", .description = description})) co_return;
    const auto snapshot = ChessSessionCheckpoint::capture(session, 0);
    std::string detail;
    if (!ChessModHook::resumeVerifiedReplay(snapshot, *Save::getInstance(), detail))
    {
        co_await showChessMessage(ui, contentLoadError("無法接手此步", detail), 20);
        co_return;
    }
    complete(true);
}

UiTask<> Viewer::playback(UiFlow& ui)
{
    double last = Engine::getTicks();
    for (;;)
    {
        co_await ui.nextDisplayFrame();
        const auto now = Engine::getTicks();
        const auto delta = std::min(100.0, now - last);
        last = now;
        if (!playing_ || !ui.ownsInput(*this) || actionRunning()) continue;
        elapsed_ += delta * speeds[speed_];
        if (position_ == timeline_.count())
        {
            if (motions_.empty() || elapsed_ >= ChessPreparationCardMotion::duration) pause();
            continue;
        }
        if (position_ == selected_)
        {
            const double dwell = row().battle ? 2400 : row().upgrade || options_ ? 1450 : 680;
            if (elapsed_ >= dwell) display(position_, position_ + 1);
        }
        else if (elapsed_ >= (options_ ? 1100 : 460))
        {
            if (row().battle && !autoSkip_) co_await watch(ui, selected_);
            else display(selected_, selected_, true);
        }
    }
}
} // namespace

UiTask<bool> watchChessReplay(UiFlow& ui, ParsedChessSavePayload source, bool automaticSlot)
{
    auto& host = ChessApplicationSessionHost::instance();
    const auto difficulty = host.checkpointDifficulty(source.checkpoint);
    if (!difficulty)
    {
        co_await showChessMessage(ui, "存檔難度無效。");
        co_return false;
    }
    const auto roots = chessContentRootsForDataRoot(KysChess::pathFromUtf8(GameUtil::PATH()));
    ScenePreloader::LoadQueue loads;
    loads.addFiles("場景資料", {ChessContentLoader::subMapFile(roots)});
    std::string detail;
    enqueueGameRules(loads, roots, *difficulty, detail);
    co_await ScenePreloader::finishLoading(ui, loads, "正在讀取重播…");
    if (!host.hasContentFor(*difficulty))
    {
        co_await showChessMessage(ui, contentLoadError("重播規則載入失敗", detail), 20);
        co_return false;
    }
    ChessReplayTimeline timeline(host.contentFor(*difficulty), std::move(source.checkpoint));
    Verification progress(timeline);
    if (!co_await ui.run(progress, progress.run(ui))) co_return false;
    if (!timeline.ready())
    {
        co_await showChessMessage(ui, "重播驗證失敗：" + timeline.error(), 24);
        co_return false;
    }
    auto& scene = Save::getInstance()->scene;
    auto favorites = chessReplayFavorites(source.scene, ui.location() ? &scene : nullptr);
    Viewer viewer(timeline, automaticSlot);
    const bool tookOver = co_await ui.run(viewer, viewer.playback(ui));
    if (!viewer.error.empty()) co_await showChessMessage(ui, viewer.error, 24);
    if (tookOver)
    {
        scene.favoriteRoleIds = std::move(favorites);
#ifdef __EMSCRIPTEN__
        EM_ASM({ Module.kysSaves.forget(); });
#endif
        if (auto* location = ui.location())
        {
            location->restoreFromSave();
            co_await location->preloadAssets(ui);
        }
    }
    co_return tookOver;
}
} // namespace KysChess
