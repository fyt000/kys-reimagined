#include "SwarmChoices.h"

#include "Button.h"
#include "ChessGlossaryUi.h"
#include "GameUtil.h"
#include "SwarmInspection.h"
#include "SwarmPause.h"
#include "SwarmUi.h"
#include "UiFlow.h"
#include "UiGeometry.h"

#include <algorithm>
#include <format>
#include <variant>

namespace KysChess::Swarm
{
GearComparison compareGear(const Build& current, const Build& projected, Slot slot)
{
    const auto old = current.worn(slot);
    const auto next = projected.worn(slot);
    const auto suit = suitOf(next.gear);
    const int previous = old ? current.pieces(suitOf(old.gear)) : 0;
    const bool brokeSet = previous >= 2 && old.gear != next.gear;
    GearComparison change{old, next, current.pieces(suit), projected.pieces(suit), brokeSet ? previous : 0};
    if (current.pairing() != projected.pairing())
    {
        change.lostPair = current.pairing();
        change.gainedPair = projected.pairing();
    }
    return change;
}

namespace
{
using namespace ChessUiStyle;

struct GiftText
{
    const char* category;
    std::string name;
    std::variant<ChessSelectionImage, Icon> image;
    std::string description;
    std::string extra;
    Color accent;
};

GiftText describe(const Combat& fight, const Build& projected, Choice choice, Source source)
{
    const auto& content = fight.catalog;
    const auto& build = fight.build;
    const int i = choice.key;
    switch (choice.gift)
    {
    case Gift::Technique:
    {
        const Art art = Art(i);
        const auto& spec = Arts[i];
        const auto rank = build.rank(art);
        const auto next = projected.rank(art);
        const auto path = build.form(art);
        const bool mastered = build.evolved(art);
        const bool evolve = projected.evolved(art);
        return {mastered ? "精進絕學" : evolve ? "悟出絕學" : rank < FormRank && next >= FormRank ? "可選招式分支" : rank ? "精進武學" : "新武學",
            mastered ? spec.ultimate : content.move(art).Name, skillImage(content.move(art)),
            path == Form::None ? spec.description : std::format("【{}】{}", formInfo(art, path).name, formInfo(art, path).summary),
            {}, evolve ? gold : context};
    }
    case Gift::Inner:
    {
        const InnerSkill inner = InnerSkill(i);
        const bool evolve = projected.evolvedCount() > build.evolvedCount();
        return {evolve ? "悟出絕學" : build.rank(inner) ? "精進內功" : "新內功",
            content.inner(inner).Name, skillImage(content.inner(inner)), InnerSkills[i].description, {}, evolve ? gold : positive};
    }
    case Gift::Treasure:
    {
        const auto& relic = Relics[i];
        const auto& item = content.item(relic.item);
        return {"珍寶", item.name, itemImage(item), relic.effect, {}, exclusive};
    }
    case Gift::Gear:
    case Gift::Temper:
    {
        const auto gear = Gear(i);
        const auto next = projected.worn(slotOf(gear));
        const auto& item = content.item(Equipment[i].item);
        return {choice.gift == Gift::Temper ? "淬鍊" : SlotNames[id(slotOf(gear))],
            item.name, itemImage(item), gearEffect(next), {}, gradeTint(next.rank)};
    }
    case Gift::Trait:
        return {TraitGroups[i/TraitPool], Traits[i].name, skillImage(content.traitSkill(Trait(i))), Traits[i].effect,
            {}, positive};
    case Gift::Form:
    {
        const auto path = Form(choice.ranks);
        const auto& info = formInfo(Art(i),path);
        return {path == Form::Hidden ? "祕傳" : path == Form::First ? "第一式" : "第二式",
            info.name, formIcon(Art(i), path), info.effect, {}, path == Form::Hidden ? exclusive : path == Form::First ? context : gold};
    }
    case Gift::Heal:
        return {"休養", "滿血再戰", Icon::Cultivation, "解除負面狀態，立即回滿生命", "目前生命已滿", positive};
    case Gift::Power:
        return {"淬鍊", "百尺竿頭", Icon::HeavyStrike, "本局傷害 +5%", {}, gold};
    case Gift::Insight:
        return {"收穫", "參禪入定", Icon::Book, "本局結算時增加 12 點基礎悟性", "可在局外用於長久修煉", gold};
    case Gift::Challenge:
        return {"迎戰", Trial{.source = source}.title(), siteStyle(source).icon,
            source == Source::Sword ? "在 22 秒內擊敗三名劍客，留意交錯的突進。" :
            source == Source::Bell ? "在 13 秒內依次踏過三道發亮的鐘印，避開追身掌印。" :
                "在 18 秒內守住陣地共 10 秒，其間墨影加速湧入。",
            "成功可得寶匣，並吸取全場玉露", negative};
    case Gift::Magnet:
    {
        int jade{};
        for (const auto& drop : fight.loot)
            if (drop.kind == Loot::Jade && !drop.pulled) jade += drop.value;
        return {"聚氣", "海納百川", Icon::AttackFormRing, "吸取全場玉露，獲得散落的閱歷",
            jade ? std::format("可再吸取 {} 點玉露", jade) : "目前沒有散落的玉露", context};
    }
    case Gift::Refresh:
        return {"機緣", "另闢蹊徑", Icon::Refresh, "本局額外獲得 3 次重選與 2 次封禁", {}, positive};
    }
    std::unreachable();
}

struct StatChange
{
    Icon icon;
    const char* name;
    std::string before, after;
    bool improved;
};

struct RewardPreview
{
    Build result;
    GiftText text;
    PanelTextLayout effect;
    std::optional<GearComparison> gear;
    std::vector<StatChange> changes;
    std::vector<const TechniqueLink*> learned;
    std::vector<Combo> awakenedCombos;
    Combo relatedCombo = Combo::Count;
    ChessInfoCardContent comparison;
};

int storedRank(const Combat& fight, int key)
{
    return std::max(fight.expedition.legacy.ranks[key], fight.record.finds.shipped[key]);
}

ChessInfoCardContent gearComparison(const Combat& fight, const RewardPreview& preview)
{
    const auto& change = *preview.gear;
    const auto next = change.offered;
    const auto slot = slotOf(next.gear);
    ChessInfoCardContent info{std::format("{}比較", SlotNames[id(slot)]), {}, gold};
    info.valueStyle = ChessValueStyle::StatChange;
    const auto add = [&](std::string text, PanelTextTone tone, int gap = 0, int indent = 0) {
        info.rows.push_back({.text = std::move(text), .indentUnits = indent, .spacingBefore = gap, .spacingAfter = 3,
            .wrapping = DisplayTextWrapping::Prose, .tone = tone});
    };
    const auto piece = [&](const char* action, Piece item, int gap) {
        const auto& name = fight.catalog.item(Equipment[id(item.gear)].item).name;
        add(std::format("{}    {}    {}", action, name, GradeNames[item.rank]), gradeTone(item.rank), gap);
        add(gearEffect(item), PanelTextTone::Body, 0, 2);
    };
    if (change.current) piece("目前", change.current, 0);
    else add("此欄尚未裝備", PanelTextTone::Inactive);
    piece(change.upgrade() ? "升級" : "換上", next, 10);
    if (change.lostPair != Pairing::Count)
    {
        const auto& lost = Pairings[id(change.lostPair)];
        add(std::format("失去混搭    {}", lost.name), PanelTextTone::Penalty, 10);
        add(lost.effect, PanelTextTone::Inactive, 0, 2);
    }
    const auto pairing = pairingOf(next.gear);
    const auto& pair = Pairings[id(pairing)];
    if (pair.unlocked(fight.expedition.legacy.collected()))
    {
        const bool active = preview.result.pairing() == pairing;
        add(pairingTitle(next.gear, active), active ? PanelTextTone::Effect : PanelTextTone::Context, 10);
        add(pair.effect, active ? PanelTextTone::Body : PanelTextTone::Inactive, 0, 2);
    }
    for (const auto& row : preview.changes)
        add(std::format("{}    {}  →  {}", row.name, row.before, row.after),
            row.improved ? PanelTextTone::Effect : PanelTextTone::Penalty, 0, 2);
    if (change.lostThreshold)
    {
        const auto& old = Suits[id(suitOf(change.current.gear))];
        add(std::format("失去{} {} 件效果", old.name, change.lostThreshold), PanelTextTone::Penalty, 10);
        add(change.lostThreshold == 3 ? old.full : old.pair, PanelTextTone::Inactive, 0, 2);
    }
    const auto& suit = Suits[id(suitOf(next.gear))];
    add(std::format("換裝後    {}    {} / 3", suit.name, change.piecesAfter), PanelTextTone::Heading, 10);
    for (int n : {2, 3})
    {
        const bool active = change.piecesAfter >= n;
        const auto tone = active ? PanelTextTone::Effect : PanelTextTone::Inactive;
        add(std::format("{} 件{}    {}", n, active ? "生效" : "未啟動", n == 2 ? suit.pair : suit.full), tone, 3);
    }
    const int key = id(next.gear);
    add(storedRank(fight, key) >= next.rank ? "已有同等或更高品級，無須再帶回。" :
        fight.record.finds.shipped[key] ? "本局已寄過此物，破卷時仍有機會帶回升級品。" :
        "寄回或破卷帶回，才會收入藏兵庫。", PanelTextTone::Context, 10);
    return info;
}

RewardPreview makePreview(const Combat& fight, Choice choice, Source source, int width)
{
    RewardPreview preview{fight.build};
    auto& next = preview.result;
    next.take(choice);
    preview.text = describe(fight, next, choice, source);
    const PanelTextSourceRow row{.text = preview.text.description, .spacingAfter = 4,
        .wrapping = DisplayTextWrapping::Prose, .highlightValues = true};
    preview.effect = layoutPanelText(std::span(&row, 1), width, 18);
    const auto before = buildStats(fight.build);
    const auto after = buildStats(next);
    for (std::size_t i = 0; i < before.size(); ++i)
        if (before[i].value != after[i].value)
            preview.changes.push_back({before[i].icon, before[i].name, before[i].value, after[i].value,
                after[i].benefit > before[i].benefit});
    const int hp = fight.player.unit->vitals.hp;
    if (choice.gift == Gift::Heal && hp < next.stats().life)
        preview.changes.push_back({Icon::Cultivation, "生命", std::to_string(hp), std::to_string(next.stats().life), true});
    if (choice.gift == Gift::Gear || choice.gift == Gift::Temper)
    {
        preview.gear = compareGear(fight.build, next, slotOf(Gear(choice.key)));
        preview.comparison = gearComparison(fight, preview);
    }
    if (canStudy(choice.gift))
        for (const auto& link : fight.techniques())
            if (link.unlocked(next) && !link.unlocked(fight.build)) preview.learned.push_back(&link);
    if (choice.gift == Gift::Technique)
    {
        const Art art = Art(choice.key);
        for (int c = 0; c < id(Combo::Count); ++c)
        {
            const auto comboId = Combo(c);
            const auto& combo = Combos[c];
            if (combo.primary != art && combo.partner != art) continue;
            if (next.comboActive(comboId) && !fight.build.comboActive(comboId))
                preview.awakenedCombos.push_back(comboId);
            if (preview.relatedCombo == Combo::Count || fight.build.rank(combo.primary == art ? combo.partner : combo.primary))
                preview.relatedCombo = comboId;
        }
    }
    return preview;
}

void insetPanel(UiRect box, Color tint)
{
    cardFill(box, {tint.r, tint.g, tint.b, 19});
}

constexpr int StatStep = 26;

// The first lesson covers the seven opening choices. Mastery recipes stay available in details.
constexpr std::array OpeningTips{
    "沿著人群邊緣走，等第三拳震開背後的追兵。",
    "把追兵引成一列，一劍就能穿過整隊。",
    "等敵人從兩側靠近，再從人群邊緣擦身而過。",
    "繞著毒霧走，讓追兵在霧裡多留一會兒。",
    "與敵人拉開距離，讓指勁散開打中更多人。",
    "側身繞過敵人，讓金鈴沿著人群掃過。",
    "趁敵人慢下來，從包圍的缺口穿出去。"
};
static_assert(OpeningTips.size() == id(Art::Frost)+1);

void drawChanges(const RewardPreview& preview, UiRect box)
{
    int y = box.y;
    for (const auto& row : preview.changes)
    {
        const int right = box.x+box.w;
        const int arrow = right - displayTextAdvance(row.after, 17) - 23;
        symbol(row.icon, {box.x, y, 21, 21}, muted);
        label(row.name, 17, box.x+30, y+2, muted);
        alignRight(row.before, 17, arrow-9, y+2, muted);
        symbol(Icon::Right, {arrow,y+4,14,14}, muted);
        alignRight(row.after, 17, right, y+2, row.improved ? positive : negative);
        y += StatStep;
    }
}

class GuardedRegion final : public UiRegion
{
public:
    explicit GuardedRegion(std::function<bool()> ready, UiRect frame = {}) : UiRegion(frame), ready_(std::move(ready)) {}

private:
    std::function<bool()> ready_;
    PointerResult onPointerEvent(const PointerEvent& event) override
    {
        if (event.phase == PointerPhase::ButtonDown && !ready_()) return PointerResult::Handled;
        return UiRegion::onPointerEvent(event);
    }
};

class Choices final : public UiScreen<int>
{
public:
    Choices(Game& game, FrameBudget& budget) : game_(game), content_(game.fight().catalog)
    {
        setFocusNavigation(UiFocusDirection::Spatial);
        const auto& offer = *game.offer();
        const auto first = offer.cards[0].gift;
        const auto& f = game.fight();
        firstLesson_ = offer.source == Source::Level && first == Gift::Technique && f.player.level == 2
            && f.expedition.hero <= Hero::Swordsman && !f.build.studies().heroes[id(Hero::Healer)] && f.build.opening();
        const auto options = std::span(offer.cards).first(offer.count);
        const bool hasDetails = std::ranges::any_of(options, [](Choice option) {
            return canStudy(option.gift) || option.gift == Gift::Gear || option.gift == Gift::Temper;
        });
        const bool treasures = std::ranges::all_of(options, [](Choice option) { return option.gift == Gift::Treasure; });
        if (first == Gift::Trait) height_ = 300;
        else if (first == Gift::Form) height_ = 356;
        else if (treasures) height_ = 242;
        else if (!hasDetails) height_ = 282;
        gridHeight_ = height_ + (hasDetails ? 58 : 0);
        offset_ = (412 - gridHeight_) / 2;
        for (int i = 0; i < offer.count; ++i)
        {
            cards_[i] = addChild<GuardedRegion>([this] { return banishing_ || guardElapsed(); });
            cards_[i]->onClick([this, i] { pickCard(i, true); });
            onShortcut(SDL_Keycode(SDLK_1 + i), [this, i] { pickCard(i, false); });
        }
        for (int i = 0; i < offer.count; ++i)
        {
            const auto box = cell(i);
            eyes_[i] = addChild<Button>("", UiRect{box.x,box.y+height_+8,box.w,50}, 17, false, Icon::Eye);
        }
        cards_[0]->focus();
        if (offer.cards[0].gift == Gift::Gear)
        {
            pass_ = addChild<GuardedRegion>([this] { return guardElapsed(); }, UiRect{482,581-offset_,316,48});
            pass_->onClick([this] { if (guardElapsed()) complete(3); });
            onShortcut(SDLK_4, resultAction(3));
        }
        else
        {
            skip_ = addChild<UiRegion>(UiRect{508,581-offset_,206,48});
            const UiAction skip = [this] {
                if (banishing_) { banishing_ = false; return; }
                if (game_.skipOffer()) complete(-2);
            };
            skip_->onClick(skip);
            onShortcut(SDLK_X, skip);
            banish_ = addChild<UiRegion>(UiRect{726,581-offset_,206,48});
            const UiAction toggleBanish = [this] {
                if (!anyBanishable()) return;
                banishing_ = !banishing_;
            };
            banish_->onClick(toggleBanish);
            onShortcut(SDLK_B, toggleBanish);
        }
        reroll_ = addChild<UiRegion>(UiRect{pass_ ? 894 : 944,581-offset_,pass_ ? 264 : 214,48});
        const UiAction reroll = [this] {
            banishing_ = false;
            if (game_.reroll()) updateCards();
        };
        reroll_->onClick(reroll);
        onShortcut(SDLK_R, reroll);
        onBack([this,&budget](UiFlow ui) -> UiTask<> {
            if (banishing_)
            {
                banishing_ = false;
                co_return;
            }
            co_await pauseRun(ui, game_, budget);
            if (game_.outcome() != Outcome::Playing) complete(-1);
        });
        onShortcut(SDLK_P, backAction());
        onShortcut(SDL_GAMEPAD_BUTTON_START, backAction());
        addChild<Button>("暫停", UiRect{122,581-offset_,142,48}, 18, false, Icon::Pause)->onClick(backAction());
        updateCards();
        openedAt_ = Engine::getTicks();
        onOpen([this] { openedAt_ = Engine::getTicks(); enterArmed_ = southArmed_ = false; });
    }

private:
    static constexpr double InputGuardMs = 380.0;
    Game& game_;
    const Catalog& content_;
    std::array<UiRegion*, 3> cards_{};
    std::array<Button*, 3> eyes_{};
    int height_ = 354;
    int gridHeight_{}, offset_{};
    bool firstLesson_{};
    bool banishing_{};
    bool enterArmed_{};
    bool southArmed_{};
    double openedAt_ = Engine::getTicks();
    std::vector<RewardPreview> previews_;
    bool showKeys_ = !GameUtil::isMobileDevice();
    UiRegion *reroll_{}, *pass_{}, *banish_{}, *skip_{};
    PreviewGuard preview_;

    bool guardElapsed() const { return Engine::getTicks() - openedAt_ >= InputGuardMs; }

    bool anyBanishable() const
    {
        const auto& f = game_.fight();
        const auto& offer = *game_.offer();
        for (int i = 0; i < offer.count; ++i)
            if (f.build.canBanish(offer, i)) return true;
        return false;
    }

    void pickCard(int i, bool guarded)
    {
        if (banishing_)
        {
            if (game_.banish(i))
            {
                banishing_ = false;
                updateCards();
            }
            return;
        }
        if (guarded && !guardElapsed()) return;
        complete(i);
    }

    UiRect cell(int i) const
    {
        return UiGeometry::gridCell({122,143+offset_,1036,gridHeight_}, i, 3, 1, {16,0});
    }

    bool onButtonInput(ShortcutKey key, bool pressed, bool repeated) override
    {
        if (pressed) showKeys_ = std::holds_alternative<SDL_Keycode>(key);
        // Space is strictly Dash in combat and must never skip or confirm a reward card.
        if (key == ShortcutKey(SDLK_SPACE)) return true;
        // Require a fresh post-guard press before accepting its corresponding release so
        // buttons held from combat or pressed during the guard cannot confirm on release.
        bool* armed = key == ShortcutKey(SDLK_RETURN) ? &enterArmed_ :
            key == ShortcutKey(SDL_GAMEPAD_BUTTON_SOUTH) ? &southArmed_ : nullptr;
        if (armed)
        {
            if (pressed)
            {
                *armed = !repeated && guardElapsed();
                return !*armed;
            }
            return !std::exchange(*armed, false);
        }
        return false;
    }

    void keycap(const std::string& key, int x, int y) const
    {
        if (!showKeys_) return;
        const UiRect box{x,y,26,26};
        outline(box,line);
        centered(key, 16, box, muted);
    }

    void action(UiRegion* area, Icon icon, const char* title, const std::string& amount, const char* key,
        bool warning = false) const
    {
        const auto box = area->bounds();
        auto state = area->interaction();
        state.warning = warning;
        controlSurface(box, state);
        const auto tint = state.disabled ? muted : warning ? negative : gold;
        const int x = box.x+(showKeys_ ? 16 : 28);
        symbol(icon, {x, box.y+12, 22, 22}, tint);
        label(title, 17, x+28, box.y+15, state.disabled ? muted : warning ? negative : ink);
        label(amount, 16, x+38+displayTextAdvance(title,17), box.y+16, tint);
        keycap(key, box.x+box.w-38, box.y+11);
    }

    void updateCards()
    {
        const auto& f = game_.fight();
        const auto& offer = *game_.offer();
        reroll_->setVisible(offer.alternatives);
        reroll_->setEnabled(f.build.canReroll(offer));
        if (banish_)
        {
            const bool allowBan = (offer.source == Source::Level || offer.source == Source::Stele || offer.source == Source::Chest)
                && offer.cards[0].gift != Gift::Form && offer.cards[0].gift != Gift::Trait;
            const bool hasBan = allowBan && anyBanishable();
            banish_->setVisible(allowBan);
            banish_->setEnabled(hasBan);
            if (!hasBan) banishing_ = false;
        }
        if (skip_)
        {
            const bool allowSkip = offer.source == Source::Level || offer.source == Source::Stele || offer.source == Source::Chest;
            skip_->setVisible(allowSkip && offer.cards[0].gift != Gift::Form && offer.cards[0].gift != Gift::Trait);
            skip_->setEnabled(f.build.canSkip(offer));
        }
        previews_.clear();
        for (int i = 0; i < offer.count; ++i)
        {
            const auto choice = offer.cards[i];
            auto box = cell(i);
            const auto& card = previews_.emplace_back(makePreview(f, choice, offer.source, box.w-40));
            const bool details = canStudy(choice.gift) || card.gear;
            auto* eye = eyes_[i];
            eye->setVisible(details);
            if (details) box.h = height_;
            cards_[i]->setFrame(box);
            if (!details) continue;
            const auto& learned = card.learned;
            eye->action = !firstLesson_ && !learned.empty();
            if (card.gear)
            {
                eye->action = card.gear->gainedPair != Pairing::Count;
                eye->text = card.gear->current ? "比較裝備" : "查看套裝";
                eye->onClick(chessInfoPopoverAction(eye->bounds(), card.comparison));
            }
            else
            {
                eye->text = firstLesson_ || learned.empty() ? "查看詳情" : learned.size() == 1 ?
                    std::format("新戰訣    {}", learned.front()->name) : std::format("查看新戰訣    × {}", learned.size());
                eye->onClick([this,i](UiFlow ui) {
                    return previewChoice(ui, game_.fight(), game_.offer()->cards[i]);
                });
            }
        }
    }

    void drawTopmostOverlay() override
    {
        if (!preview_.ready(usesKeyboardFocus())) return;
        for (int i = 0; i < game_.offer()->count; ++i)
        {
            if (!eyes_[i]->getVisible() || !inspecting(eyes_[i]->interaction())) continue;
            const auto& card = previews_[i];
            if (card.gear) return drawChessInfoPreview(card.comparison, eyes_[i]->bounds());
            const auto& learned = card.learned;
            if (firstLesson_ || learned.empty())
                return preview(eyes_[i]->bounds(), "選取預覽", "查看取得後的效果，返回時仍可挑選其他獎勵。", context);
            const auto& first = *learned.front();
            return preview(eyes_[i]->bounds(), first.name, first.description, positive,
                learned.size() > 1 ? std::format("點選查看全部 {} 項新戰訣", learned.size()) : "點選查看領悟條件與招式");
        }
    }

    void equipment(const RewardPreview& card, UiRect box) const
    {
        const auto& change = *card.gear;
        const auto next = change.offered;
        const auto old = change.current;
        const int x = box.x+20, right = box.x+box.w-20;
        const int y = box.y+196;
        const auto suit = suitOf(next.gear);
        const auto& set = Suits[id(suit)];

        if (old)
        {
            const auto& existing = content_.item(Equipment[id(old.gear)].item);
            label(change.upgrade() ? "升級" : "替換", 16, x, y+5, muted);
            drawImage("item", existing.iconId, {x+51,y-2,30,30});
            if (change.upgrade())
            {
                const auto after = gearValue(next);
                const int arrow = right-displayTextAdvance(after,17)-25;
                alignRight(gearValue(old), 17, arrow-10, y+5, muted);
                symbol(Icon::Right, {arrow,y+7,14,14}, muted);
                alignRight(after, 17, right, y+5, positive);
            }
            else
            {
                label(existing.name, 17, x+91, y+5, ink);
                alignRight(GradeNames[old.rank], 16, right, y+5, gradeTint(old.rank));
            }
        }
        else
        {
            symbol(Icon::Armor, {x, y+2, 22, 22}, positive);
            label("直接穿戴至空欄", 17, x+32, y+5, positive);
        }
        if (change.lostThreshold)
        {
            symbol(Icon::Down, {x, y+37, 14, 14}, negative);
            const auto& lost = Suits[id(suitOf(old.gear))];
            label(std::format("失去{} {} 件效果", lost.name, change.lostThreshold), 16, x+24, y+35, negative);
            if (change.lostThreshold == 3) alignRight("保留 2 件", 15, right, y+36, muted);
        }
        if (change.lostPair != Pairing::Count)
            alignRight(std::format("失去混搭  {}", Pairings[id(change.lostPair)].name), 16, right, y+35, negative);

        const int pieces = change.piecesAfter;
        const bool active = pieces >= 2;
        const auto tint = active ? positive : muted;
        const UiRect band{box.x+12, box.y+260, box.w-24, box.h-272};
        const auto pairing = pairingOf(next.gear);
        if (card.result.pairing() == pairing)
        {
            const auto& pair = Pairings[id(pairing)];
            const bool gained = change.gainedPair == pairing;
            insetPanel(band, positive);
            if (gained) outline(band, {positive.r,positive.g,positive.b,108});
            symbol(Icon::Link, {band.x+11,band.y+11,20,20}, positive);
            label(std::format("{}混搭  {}", gained ? "啟動" : "保留", pair.name), 17, band.x+39, band.y+12, positive);
            alignRight(std::format("{}  {} / 3", set.name, pieces), 16, band.x+band.w-12, band.y+13, tint);
            label(pair.effect, 16, band.x+13, band.y+39, ink, band.w-24, 2, 4);
            return;
        }
        if (active) insetPanel(band, tint);
        else cardFill(band);
        if (change.activates()) outline(band, {tint.r,tint.g,tint.b,108});
        symbol(active ? Icon::Link : Icon::Lock, {band.x+11,band.y+11,20,20}, tint);
        label(set.name, 17, band.x+39, band.y+12, active ? ink : muted);
        if (change.piecesBefore != pieces)
        {
            label(std::to_string(change.piecesBefore), 16, band.x+88, band.y+13, muted);
            symbol(Icon::Right, {band.x+104,band.y+15,12,12}, muted);
            label(std::to_string(pieces), 16, band.x+124, band.y+13, tint);
        }
        else label(std::format("{} / 3", pieces), 16, band.x+88, band.y+13, tint);
        const auto status = !active ? "兩件啟動" :
            std::format("{} {} 件", change.activates() ? "啟動" : "保留", pieces);
        alignRight(status, 16, band.x+band.w-12, band.y+12, tint);
        label(pieces == 3 ? set.full : set.pair, 16, band.x+13, band.y+40, tint, band.w-24, 2, 4);
    }

    void partnership(const RewardPreview& card, Choice choice, UiRect band) const
    {
        if (firstLesson_)
        {
            insetPanel(band, context);
            symbol(Icon::Speed, {band.x+14,band.y+29,24,24}, context);
            label(OpeningTips[choice.key], 17, band.x+50, band.y+18, ink, band.w-63, 2, 6);
            return;
        }
        if (!card.awakenedCombos.empty())
        {
            const auto first = card.awakenedCombos.front();
            const auto& combo = Combos[id(first)];
            const Art other = combo.primary == Art(choice.key) ? combo.partner : combo.primary;
            insetPanel(band, exclusive);
            outline(band, {exclusive.r, exclusive.g, exclusive.b, 148});
            drawImage("chess-magic-icons", content_.move(other).IconID, {band.x+12,band.y+(band.h-42)/2,42,42});
            if (card.awakenedCombos.size() == 1)
            {
                label(std::format("組合 · {}", combo.name), 17, band.x+64, band.y+8, exclusive);
                alignRight("立即啟用", 15, band.x+band.w-12, band.y+9, gold);
                label(combo.summary, 15, band.x+64, band.y+33, ink, band.w-74, 2, 3);
            }
            else
            {
                std::string names;
                for (const auto c : card.awakenedCombos)
                {
                    if (!names.empty()) names += "、";
                    names += Combos[id(c)].name;
                }
                label(std::format("組合 × {}", card.awakenedCombos.size()), 17, band.x+64, band.y+8, exclusive);
                alignRight("立即啟用", 15, band.x+band.w-12, band.y+9, gold);
                label(std::format("同時啟用：{}", names), 15, band.x+64, band.y+33, ink, band.w-74, 2, 3);
            }
            return;
        }
        const auto& next = card.result;
        const bool inner = choice.gift == Gift::Inner;
        const auto art = inner ? next.partner(InnerSkill(choice.key)) : Art(choice.key);
        if (art == Art::Count)
        {
            insetPanel(band, positive);
            centered("修習即生效，無需搭配武學", 16, band, positive);
            return;
        }
        const auto& spec = Arts[id(art)];
        const auto skill = inner ? InnerSkill(choice.key) : next.partner(art);
        const auto& partner = inner ? content_.move(art) : content_.inner(skill);
        const auto rank = inner ? next.rank(art) : next.rank(skill);
        const auto& harmony = Harmonies[id(art)];
        const bool evolved = next.evolved(art);
        const auto tint = evolved ? gold : rank ? positive : context;
        insetPanel(band, tint);
        drawImage("chess-magic-icons", partner.IconID, {band.x+12,band.y+(band.h-42)/2,42,42});
        if (next.harmonious(art) && !game_.fight().build.harmonious(art))
        {
            label(harmony.name, 17, band.x+66, band.y+10, exclusive);
            alignRight("新合招", 15, band.x+band.w-12, band.y+11, exclusive);
            label(harmony.effect, 16, band.x+66, band.y+35, ink, band.w-78, 2, 4);
            return;
        }
        if (evolved)
        {
            label(spec.ultimate, 17, band.x+66, band.y+5, gold);
            alignRight(game_.fight().build.evolved(art) ? "已領悟" : "新領悟", 15, band.x+band.w-12, band.y+6, gold);
            label(masteryEffect(art, next.form(art)), 16, band.x+66, band.y+26, ink, band.w-78, 3, 2);
            return;
        }
        const bool both = !inner && !rank && next.matches(art, harmony.inner);
        label(both ? partner.Name + " 或 " + content_.inner(harmony.inner).Name : partner.Name,
            17, band.x+66, band.y+10, ink, band.w-73);
        const auto state = rank ? std::format("{} 重", rank) : "未修習";
        if (!both) alignRight(state, 15, band.x+band.w-12, band.y+11, rank ? tint : muted);
        if (!inner && card.relatedCombo != Combo::Count)
        {
            const auto& combo = Combos[id(card.relatedCombo)];
            const Art mate = combo.primary == art ? combo.partner : combo.primary;
            const bool ownedMate = next.rank(mate) > 0;
            const int needRank = next.comboRank(card.relatedCombo);
            const auto pairText = needRank > 1
                ? std::format("配{}（{} {}重）成「{}」", content_.move(mate).Name,
                    content_.move(combo.primary).Name, needRank, combo.name)
                : std::format("絕學「{}」 · 配{}成「{}」", spec.ultimate, content_.move(mate).Name, combo.name);
            label(pairText, 15, band.x+66, band.y+37, ownedMate ? exclusive : tint, band.w-74, 2, 3);
        }
        else
            label(std::format("武學 {} 重可悟「{}」", next.masteryRank(), spec.ultimate),
                16, band.x+66, band.y+44, tint, band.w-74, 2, 3);
    }

    void instantReward(const RewardPreview& card, UiRect box, bool challenge) const
    {
        const UiRect band{box.x+12, box.y+box.h-76, box.w-24, 64};
        const auto tint = challenge ? gold : card.text.accent;
        insetPanel(band, tint);
        if (!card.changes.empty())
            return drawChanges(card, {band.x+13, band.y+21, band.w-26, 21});
        symbol(challenge ? Icon::Bag : Icon::Spark, {band.x+13, band.y+20, 24, 24}, tint);
        const auto& text = card.text.extra;
        const bool single = displayTextAdvance(text, 16) <= band.w-58;
        label(text, 16, band.x+46, band.y+(single ? 24 : 14), tint, band.w-58, 2, 4);
    }

    void card(int i) const
    {
        const auto& f = game_.fight();
        const auto& offer = *game_.offer();
        const auto box = cards_[i]->bounds();
        const auto state = cards_[i]->interaction();
        const auto choice = offer.cards[i];
        const auto& card = previews_[i];
        const auto& text = card.text;
        const auto accent = text.accent;
        const int x = box.x + 20, y = box.y;
        const int right = box.x+box.w-20;
        cardFill(box);
        controlSurface(box, state);
        const bool banTarget = banishing_ && f.build.canBanish(offer, i);
        outline(box, banTarget ? negative : inspecting(state) ? accent : line);
        if (banTarget) bannedOutline(box);
        keycap(std::to_string(i+1), x, y+15);
        label(banTarget ? "點選封禁" : text.category, 17, x+(showKeys_ ? 38 : 0), y+20, banTarget ? negative : accent);
        if (choice.gift == Gift::Technique && !banTarget)
        {
            const auto role = Arts[choice.key].role;
            const int rankNow = f.build.rank(Art(choice.key));
            const int shift = rankNow ? displayTextAdvance(std::format("+{} 重", choice.ranks), 16) + 12 : 0;
            alignRight(role, 15, right - shift, y+21, muted);
        }
        const UiRect picture{x, y+55, 76, 76};
        if (const auto* image = std::get_if<ChessSelectionImage>(&text.image)) drawImage(*image, picture);
        else symbol(std::get<Icon>(text.image), UiGeometry::inset(picture, 10), accent);
        const bool art = choice.gift == Gift::Technique, inner = choice.gift == Gift::Inner;
        const bool relic = choice.gift == Gift::Treasure;
        const int left = x+94;
        const bool metadata = art || inner || card.gear || relic;
        label(text.name, 23, left, y+(metadata ? 64 : 82), ink, right-left);
        if (card.gear)
        {
            const int stored = storedRank(f, choice.key);
            const auto status = !stored ? "未收藏" : choice.ranks > stored ? "可升品" :
                f.record.finds.shipped[choice.key] ? "已寄回" : "已收藏";
            const auto tint = choice.ranks > stored ? gold : muted;
            symbol(choice.ranks > stored ? Icon::Spark : Icon::BookmarkFilled, {right-78,y+19,17,17}, tint);
            alignRight(status, 16, right, y+20, tint);
            label(GradeNames[choice.ranks], 17, left, y+102, accent);
            rankMarks(left+47, y+108, choice.ranks);
        }
        else if (art || inner)
        {
            const int rank = art ? f.build.rank(Art(choice.key)) : f.build.rank(InnerSkill(choice.key));
            const int limit = art ? ArtMax : InnerMax;
            const auto next = rank+choice.ranks;
            label(std::format("{} 重", next), 17, left, y+102, accent);
            for (int n = 0; n < limit; ++n)
            {
                const auto tint = n < rank ? muted : n < next ? accent : line;
                UIRenderer::getInstance()->fillRoundedRect(tint, left+47+n*17, y+108, 13, 5, 2);
            }
            if (rank) alignRight(std::format("+{} 重", choice.ranks), 16, right, y+20, positive);
        }
        else if (relic)
        {
            alignRight("本局生效", 16, right, y+20, muted);
            const auto trigger = Relics[choice.key].trigger;
            label(*trigger ? trigger : "常駐效果", 16, left, y+102, accent);
        }
        drawChessTermLines(card.effect.lines, x, y+146, ChessValueStyle::StatChange);
        if (card.gear) return equipment(card, box);
        if (!canStudy(choice.gift) && choice.gift != Gift::Trait)
            return instantReward(card, box, choice.gift == Gift::Challenge);
        // An inner skill can also awaken an ultimate and grant a third stat through 兼收並蓄.
        const UiRect pair{box.x+12, y+box.h-94, box.w-24, 82};
        const int latest = inner ? pair.y-2-int(card.changes.size())*StatStep : y+195;
        const int top = std::max(y+146+card.effect.height+8, std::min(y+195, latest));
        const UiRect metrics{x, top, right-x, 51};
        if (relic)
        {
            const auto& spec = Relics[choice.key];
            if (*spec.passive)
            {
                symbol(Icon::Spark, {x,top,20,20}, positive);
                label(std::format("常駐   {}", spec.passive), 16, x+28, top+2, positive, right-x-28, 2, 3);
            }
            else drawChanges(card, metrics);
            return;
        }
        if (choice.gift == Gift::Form)
        {
            const auto& form = formInfo(Art(choice.key), Form(choice.ranks));
            insetPanel(pair, gold);
            label(std::format("絕學 · {}", Arts[choice.key].ultimate), 16, pair.x+12, pair.y+8, gold);
            label(form.mastery, 16, pair.x+12, pair.y+30, ink, pair.w-24, 3, 2);
            return;
        }
        if (art) drawArtMetrics(f.build, card.result, Art(choice.key), metrics);
        else drawChanges(card, metrics);
        if (art || inner) partnership(card, choice, pair);
    }

    void draw() override
    {
        const auto& f = game_.fight();
        const auto& offer = *game_.offer();
        const int dy = offset_;
        inspectionSurface({94,52+dy,1092,606-2*dy});
        const auto first = offer.cards[0];
        const bool branch = first.gift == Gift::Form;
        const bool trait = first.gift == Gift::Trait;
        if (branch) drawImage("chess-magic-icons",content_.move(Art(first.key)).IconID,{124,76+dy,44,44});
        else if (trait) symbol(Icon::Cultivation, {124,76+dy,44,44},positive);
        else siteBadge(offer.source, {124,76+dy,44,44});
        label(branch ? "招式分支" : trait ? "選擇特質" : siteName(offer.source), 26, 183, 85+dy, ink);
        label(branch ? content_.move(Art(first.key)).Name : std::format("{} 級", f.player.level), 18, 320, 91+dy, muted);
        if (pass_)
        {
            int x = 942;
            for (int i = id(Suit::Count)-1; i >= 0; --i)
            {
                const int count = f.build.pieces(Suit(i));
                if (!count) continue;
                const auto tint = count >= 2 ? positive : muted;
                const auto name = std::format("{}  {} 件", Suits[i].name, count);
                x -= displayTextAdvance(name, 16) + 32;
                symbol(Icon::Link, {x,88+dy,20,20}, tint);
                label(name, 16, x+27,90+dy, tint);
                x -= 16;
            }
            alignRight(x == 942 ? "尚未穿戴裝備" : "目前套裝", 16, x, 90+dy, muted);
        }
        else if (firstLesson_)
            alignRight("選一門自動出招，原有武學仍會保留", 18, 942, 90+dy, context);
        else
        {
            for (int i = 0; i < 3; ++i)
            {
                const auto info = sectionInfo(f.build, Section(i));
                controlLabel({615+112*i,75+dy,112,46}, std::format("{} / {}",info.count,info.limit), 17, ink, info.icon, info.tint);
            }
        }
        const int hp = f.player.unit->vitals.hp, life = f.build.stats().life;
        centered(std::format("{} / {}", hp, life), 17, {982,77+dy,150,26}, ink);
        meter({990,107+dy,134,5}, float(hp) / life, hp*4 < life ? enemyHealth : allyHealth);
        for (int i = 0; i < offer.count; ++i) card(i);
        if (offer.count == 2)
        {
            auto box = cell(2);
            box.h = cards_[0]->bounds().h;
            const auto stage = secretFor(Art(first.key));
            cardFill(box);
            label("未傳之式", 17, box.x+20, box.y+20, muted);
            symbol(Icon::Lock, {box.x+35,box.y+70,46,46}, muted);
            label(Stages[id(stage)].name, 23, box.x+114, box.y+82, exclusive);
            label(Secrets[id(stage)].rumor, 18, box.x+20,box.y+146,ink,box.w-40,3,4);
            controlLabel({box.x,box.y+201,box.w,44}, "解開隱聞，尋訪無名祠", 16, exclusive, Icon::Ultimate, exclusive);
            const auto locked = eyes_[0]->bounds();
            controlLabel({box.x,locked.y,box.w,locked.h}, "祕傳尚未解鎖", 17, muted, Icon::Lock, muted);
        }
        if (reroll_->getVisible()) action(reroll_, Icon::Refresh, "重選", std::format("× {}", f.build.rerolls()), "R");
        if (banish_ && banish_->getVisible())
            action(banish_, Icon::Ban, banishing_ ? "取消" : "封禁", std::format("× {}", f.build.banishes()), "B", banishing_);
        if (skip_ && skip_->getVisible())
            action(skip_, Icon::Right, "略過", std::format("× {}", f.build.skips()), "X");
        if (pass_) action(pass_, Icon::Armor, "保留原裝", "悟性 +8", "4");
        else
        {
            const bool hasExtra = (banish_ && banish_->getVisible()) || (skip_ && skip_->getVisible());
            const UiRect hint{hasExtra ? 276 : 342, 581-dy, hasExtra ? 220 : 540, 48};
            if (banishing_)
                centered("選擇一項永久封禁", 16, hint, negative);
            else if (branch)
            {
                const auto& art = Arts[first.key];
                const auto& pair = content_.inner(f.build.partner(Art(first.key)));
                drawImage("chess-magic-icons", pair.IconID, {hint.x+35, hint.y+5,38,38});
                label(std::format("本局擇一式，仍可配{}悟出「{}」", pair.Name, art.ultimate), 17,
                    hint.x+85, hint.y+15, muted);
            }
            else centered(trait ? "本局生效，同一層特質只能擇一" :
                showKeys_ && offer.count == 3 ? (hasExtra ? "1/2/3 或點選 · 空白不誤觸" : "點選一項，或按 1、2、3") : "選擇一項",
                hasExtra ? 15 : 17, hint, muted);
        }
    }
};
} // namespace

UiTask<> chooseReward(UiFlow ui, Game& game, FrameBudget& budget)
{
    Choices choices(game, budget);
    const int selected = co_await ui.run(choices);
    if (selected < 0) co_return;
    if (selected == 3) game.passEquipment();
    else game.choose(selected);
}
} // namespace KysChess::Swarm
