#include "SwarmPlay.h"

#include "Audio.h"
#include "Button.h"
#include "BattlePieceInspector.h"
#include "ChessUiCommon.h"
#include "GameUtil.h"
#include "SwarmAssets.h"
#include "SwarmChart.h"
#include "SwarmCollection.h"
#include "SwarmGame.h"
#include "SwarmRenderer.h"
#include "SwarmUi.h"
#include "UiFlow.h"
#include "UiGeometry.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <span>

namespace KysChess::Swarm
{
namespace
{
using namespace ChessUiStyle;

struct GiftText
{
    const char* category;
    std::string name;
    int icon;
    std::string description;
    std::string extra;
    Color accent;
};

Icon formIcon(Art art, Form form)
{
    using enum Icon;
    constexpr Table<Art, std::array<Icon,3>> icons{{
        {{AttackFormRanged, HeavyStrike, AttackFormChain}},
        {{RangedStrike, Duel, AttackFormRing}},
        {{AttackFormFan, AttackFormChain, CameraFollow}},
        {{AttackFormRing, Character, Formation}},
        {{AttackFormRanged, AttackFormFan, Refresh}},
        {{Armor, AttackFormRing, RangedStrike}},
        {{Speed, HeavyStrike, AttackFormChain}},
        {{AttackFormMelee, AttackFormFan, Duel}},
        {{Cultivation, AttackFormRing, Armor}},
        {{AttackFormRanged, AttackFormFan, Formation}},
        {{AttackFormChain, Seal, AttackFormRing}},
        {{AttackFormRing, HeavyStrike, Armor}}
    }};
    return icons[id(art)][id(form)-1];
}

GiftText describe(const ChessGameContent& content, const Build& build, Choice choice, Source source, bool linked)
{
    const auto join = linked ? " " : "\n可悟";
    const int i = choice.key;
    switch (choice.gift)
    {
    case Gift::Technique:
    {
        const Art art = Art(i);
        const auto& spec = Arts[i];
        const auto rank = build.rank(art);
        const auto next = rank + choice.ranks;
        const bool ready = build.rank(spec.pair) > 0;
        const bool evolve = ready && next >= build.masteryRank();
        const auto caption = evolve ? std::format("{} · {}", spec.ultimate, spec.bonus)
            : std::format("{} 重配{}{}「{}」", build.masteryRank(), itemName(content, Manuals[id(spec.pair)].item), join, spec.ultimate);
        return {evolve ? "悟出絕學" : rank ? "精進武學" : "新武學",
            std::format("{}  {} 重", artName(content, art), next), spec.icon,
            std::format("{}\n威力 {}  ·  間隔 {:.2f} 秒{}", spec.description, build.damage(art,next),
                float(build.cooldown(art,next)) / TickRate, rank < FormRank && next >= FormRank ? "\n取得後可選招式分支" : ""),
            caption, ready ? gold : context};
    }
    case Gift::Inner:
    {
        const Manual manual = Manual(i);
        const auto rank = build.rank(manual);
        const auto& spec = Manuals[i];
        const auto match = std::ranges::find(Arts, manual, &ArtInfo::pair);
        const auto art = Art(match - Arts.begin());
        const bool evolve = !rank && build.rank(art) >= build.masteryRank();
        return {evolve ? "悟出絕學" : rank ? "精進內功" : "新內功",
            std::format("{}  {} 重", itemName(content, spec.item), rank + choice.ranks), spec.item,
            spec.description, evolve ? std::format("{} · {}", match->ultimate, match->bonus)
                : std::format("配 {} 重{}{}「{}」", build.masteryRank(), artName(content, art), join, match->ultimate),
            build.rank(art) ? gold : positive};
    }
    case Gift::Treasure:
        return {"珍寶", itemName(content, Relics[i].item), Relics[i].item, Relics[i].description,
            "本局生效，最多可攜帶六件珍寶", exclusive};
    case Gift::Gear:
    case Gift::Temper:
    {
        const Piece next{Gear(i),choice.ranks};
        const auto suit = suitOf(next.gear);
        const auto slot = slotOf(next.gear);
        const auto old = build.worn(slot);
        const int pieces = build.pieces(suit) + int(!old || suitOf(old.gear) != suit);
        const auto replace = old ? std::format("{}  {}",old.gear == next.gear ? "升級" : "替換",gearName(content,old)) : "穿戴至空欄";
        return {choice.gift == Gift::Temper ? "淬鍊" : SlotNames[id(slot)], gearName(content,next), Equipment[i].item,
            std::format("{}\n{}",gearEffect(next),replace),setBonus(suit,pieces),gradeTint(next.rank)};
    }
    case Gift::Trait:
        return {TraitGroups[i/TraitPool], Traits[i].name, Traits[i].icon, Traits[i].effect,
            "本局生效，同一層只能選一項", positive};
    case Gift::Form:
    {
        const auto path = Form(choice.ranks);
        const auto& info = formInfo(Art(i),path);
        return {path == Form::Hidden ? "祕傳" : path == Form::First ? "第一式" : "第二式",
            info.name, Arts[i].icon, info.effect, std::format("仍可配{}悟出「{}」",itemName(content,
                Manuals[id(Arts[i].pair)].item),Arts[i].ultimate), path == Form::Hidden ? exclusive : path == Form::First ? context : gold};
    }
    case Gift::Heal:
        return {"休養", "滿血再戰", 5, "立即回滿生命", "適合受傷時選用", positive};
    case Gift::Power:
        return {"淬鍊", "百尺竿頭", 85, "本局傷害 +5%", "可與其他增傷效果疊加", gold};
    case Gift::Insight:
        return {"收穫", "參禪入定", 194, "本局結算時增加 12 點基礎悟性", "可在局外用於長久修煉", gold};
    case Gift::Challenge:
        return {"迎戰", Trial{.source = source}.title(),
            source == Source::Sword ? 114 : source == Source::Bell ? 175 : 69,
            source == Source::Sword ? "在 22 秒內擊敗三名劍客，留意交錯的突進。" :
            source == Source::Bell ? "在 13 秒內依次踏過三道發亮的鐘印，避開追身掌印。" :
                "在 18 秒內守住陣地共 10 秒，其間墨影加速湧入。",
            "成功可得寶匣，並吸取全場玉露", negative};
    case Gift::Magnet:
        return {"聚氣", "海納百川", 12, "吸取全場玉露，獲得散落的閱歷", "玉露越多，收益越高", context};
    case Gift::Refresh:
        return {"機緣", "另闢蹊徑", 23, "本局可額外重選兩次", "遇到不合心意的武學時使用", positive};
    }
    std::unreachable();
}

class Choices final : public UiScreen<int>
{
public:
    Choices(const ChessGameContent& content, Game& game) : UiScreen(UiLayer::Dialog), game_(game), content_(content)
    {
        setFocusNavigation(UiFocusDirection::Spatial);
        const auto& offer = *game.offer();
        for (int i = 0; i < offer.count; ++i)
        {
            const auto box = UiGeometry::gridCell({122, 201, 1036, 316}, i, 3, 1, {16, 0});
            cards_[i] = addChild<UiRegion>(box);
            cards_[i]->onClick(resultAction(i));
            onShortcut(SDL_Keycode(SDLK_1 + i), resultAction(i));
        }
        cards_[0]->focus();
        if (offer.cards[0].gift == Gift::Gear)
        {
            addChild<Button>("保留原裝  ·  基礎悟性 +8", UiRect{499,541,282,44}, 17, false, Icon::Armor)
                ->onClick(resultAction(3));
            onShortcut(SDLK_4,resultAction(3));
        }
        reroll_ = addChild<Button>("", UiRect{878, 541, 280, 44}, 18, false, Icon::Refresh);
        reroll_->onClick([this] { game_.reroll(); });
        onShortcut(SDLK_R, [this] { game_.reroll(); });
        onBack(resultAction(-1));
        addChild<Button>("行囊", UiRect{122, 541, 180, 44}, 17, false, Icon::Bag)->onClick(resultAction(-1));
    }

private:
    Game& game_;
    const ChessGameContent& content_;
    std::array<UiRegion*, 3> cards_{};
    Button* reroll_{};

    void layout() override
    {
        const auto& build = game_.fight().build;
        reroll_->setEnabled(build.canReroll(*game_.offer()));
        reroll_->text = std::format("重選   R    × {}", build.rerolls());
    }

    void draw() override
    {
        const auto& f = game_.fight();
        const auto& offer = *game_.offer();
        std::array<std::vector<const TechniqueLink*>, 3> unlocks;
        int inspected = -1;
        for (int i = 0; i < offer.count; ++i)
        {
            const auto state = cards_[i]->interaction();
            if (state.hovered || (state.focused && inspected == -1)) inspected = i;
            const auto choice = offer.cards[i];
            if (choice.gift != Gift::Technique && choice.gift != Gift::Inner && choice.gift != Gift::Form) continue;
            auto next = f.build;
            next.take(choice);
            for (const auto& link : f.techniques())
                if (link.unlocked(next) && !link.unlocked(f.build)) unlocks[i].push_back(&link);
        }
        const auto learn = inspected < 0 ? std::span<const TechniqueLink* const>{} :
            std::span<const TechniqueLink* const>{unlocks[inspected]};
        popupSurface({94, 110, 1092, learn.size() > 1 ? 586 : 500});
        const auto& style = siteStyle(offer.source);
        const auto first = offer.cards[0];
        const bool branch = first.gift == Gift::Form;
        const bool trait = first.gift == Gift::Trait;
        if (branch) asset("item",Arts[first.key].icon,{124,138,44,44});
        else if (trait) symbol(Icon::TagTalentEquipment, {124,138,44,44},positive);
        else siteBadge(offer.source, {124, 138, 44, 44});
        label(branch ? "招式分支" : trait ? "選擇特質" : siteName(offer.source), 28, 183, 146, ink);
        label(branch ? artName(content_,Art(first.key)) : std::format("{} 級", f.player.level), 18, 334, 154, muted);
        const auto counter = [](int x, Icon icon, int count, int limit, Color color) {
            symbol(icon, {x, 149, 25, 25}, color);
            label(std::format("{} / {}", count,limit), 17, x+34, 154, ink);
        };
        counter(644, Icon::Sword, f.build.artCount(), ArtLimit, gold);
        counter(758, Icon::Book, f.build.manualCount(), ManualLimit, context);
        counter(872, Icon::Bag, f.build.relicCount(), RelicLimit, exclusive);
        counter(991, Icon::Cultivation, f.player.unit->vitals.hp, f.build.stats().life, positive);
        const ArtInfo* inspect{};
        for (int i = 0; i < offer.count; ++i)
        {
            const auto box = cards_[i]->bounds();
            const auto state = cards_[i]->interaction();
            const auto choice = offer.cards[i];
            const auto description = describe(content_, f.build, choice, offer.source, !unlocks[i].empty());
            const auto accent = description.accent;
            panel(box, {21, 21, 20, 186});
            controlSurface(box, state);
            outline(box, inspecting(state) ? accent : line);
            const UiRect key{box.x+16, box.y+15, 27, 27};
            outline(key, line);
            centered(std::to_string(i+1), 16, key, muted);
            centered(description.category, 17, {box.x, box.y+13, box.w, 31}, accent);
            const UiRect picture{box.x+(box.w-62)/2, box.y+53, 62, 62};
            if (branch)
            {
                outline(picture,accent,31);
                symbol(formIcon(Art(choice.key),Form(choice.ranks)),UiGeometry::inset(picture,12),accent);
            }
            else asset("item", description.icon, picture);
            centered(description.name, 23, {box.x+10, box.y+128, box.w-20, 30}, ink);
            label(description.description, 17, box.x+22, box.y+170, ink, box.w-44, 3, 4);
            if (choice.gift == Gift::Gear || choice.gift == Gift::Temper)
            {
                const auto gear = Gear(choice.key);
                const int rank = std::max(f.expedition.legacy.ranks[choice.key],f.record.finds.shipped[choice.key]);
                const bool upgrade = choice.ranks > rank;
                symbol(upgrade ? Icon::Spark : Icon::BookmarkFilled,{box.x+box.w-42,box.y+18,18,18},upgrade ? gold : muted);
                const auto old = f.build.worn(slotOf(gear));
                const auto before = old ? f.build.pieces(suitOf(old.gear)) : 0;
                if (before >= 2 && suitOf(old.gear) != suitOf(gear))
                    label(std::format("失去{}{}件效果",Suits[id(suitOf(old.gear))].name,before),15,
                        box.x+22,box.y+215,negative);
            }
            UIRenderer::getInstance()->fillColor(line, box.x+22, box.y+238, box.w-44, 1);
            if (choice.gift == Gift::Technique || choice.gift == Gift::Inner)
            {
                const bool technique = choice.gift == Gift::Technique;
                const auto& art = technique ? Arts[choice.key] : *std::ranges::find(Arts, Manual(choice.key), &ArtInfo::pair);
                const int partner = technique ? Manuals[id(art.pair)].item : art.icon;
                const int limit = technique ? ArtMax : ManualMax;
                const int rank = technique ? f.build.rank(Art(choice.key)) : f.build.rank(Manual(choice.key));
                if (inspected == i) inspect = &art;
                for (int n = 0; n < limit; ++n)
                {
                    const auto shade = n < rank ? muted : n < rank+choice.ranks ? accent : line;
                    const int x = box.x+box.w-17-12*(limit-n);
                    UIRenderer::getInstance()->fillRoundedRect(shade, x, box.y+25, 9, 6, 2);
                }
                asset("item", partner, {box.x+22, box.y+257, 33, 33});
            }
            else
            {
                const auto icon = choice.gift == Gift::Challenge ? style.icon : choice.gift == Gift::Form ? Icon::Link :
                    choice.gift == Gift::Gear || choice.gift == Gift::Temper ? Icon::TagEquipment :
                    choice.gift == Gift::Trait ? Icon::TagTalentEquipment :
                    choice.gift == Gift::Treasure ? Icon::Bag : Icon::Spark;
                symbol(icon, {box.x+24, box.y+258, 28, 28}, accent);
            }
            if (!unlocks[i].empty())
            {
                symbol(Icon::Link, {box.x+65, box.y+250, 19, 19}, positive);
                std::string title;
                for (const auto* link : unlocks[i])
                {
                    if (!title.empty()) title += unlocks[i].size() > 2 ? "、" : " · ";
                    title += link->name;
                }
                label(title, unlocks[i].size() > 2 ? 15 : 17, box.x+90, box.y+251, positive, box.w-104, 1);
                label(description.extra, 15, box.x+66, box.y+277, accent, box.w-82, 1);
            }
            else label(description.extra, 16, box.x+66, box.y+253, accent, box.w-82, 2, 5);
        }
        if (offer.count == 2)
        {
            const auto box = UiGeometry::gridCell({122, 201, 1036, 316}, 2, 3, 1, {16, 0});
            const auto stage = secretFor(Art(first.key));
            panel(box, {21, 21, 20, 177});
            outline(box, line);
            centered("未傳之式", 17, {box.x,box.y+13,box.w,31}, muted);
            symbol(Icon::Lock, {int(box.center().x)-23,box.y+61,46,46},muted);
            centered(Stages[id(stage)].name, 22, {box.x,box.y+128,box.w,30}, exclusive);
            label(Secrets[id(stage)].rumor,17,box.x+22,box.y+172,ink,box.w-44,2,5);
            symbol(Icon::Ultimate,{box.x+24,box.y+258,28,28},exclusive);
            label("解開隱聞，尋訪無名祠。",16,box.x+66,box.y+265,exclusive);
        }
        if (first.gift == Gift::Gear) return;
        if (learn.size() > 1)
        {
            UIRenderer::getInstance()->fillColor(line, 122, 600, 1036, 1);
            for (int i = 0; i < int(learn.size()); ++i)
            {
                const auto& link = *learn[i];
                const auto box = UiGeometry::gridCell({122, 608, 1036, 78}, i, int(learn.size()), 1, {14, 0});
                asset("item", Arts[id(link.art)].icon, {box.x, box.y, 22, 22});
                label(std::format("{}  ·  {}", link.name, artName(content_, link.art)), 16,
                    box.x + 29, box.y + 3, positive, box.w-29, 1);
                label(link.description, 15, box.x, box.y+27, ink, box.w, 3, 2);
            }
        }
        if (learn.size() == 1)
        {
            const auto& link = *learn.front();
            asset("item", Arts[id(link.art)].icon, {328, 544, 38, 38});
            label(link.description, 16, 380, 544, positive, 475, 2, 4);
        }
        else if (inspect)
        {
            symbol(Icon::Ultimate, {344, 552, 23, 23});
            label(std::format("{}   ·   {}", inspect->ultimate, inspect->bonus), 17, 379, 555, gold, 464);
        }
        else centered(branch ? "本局只能選一式，領悟絕學後仍然生效" : "點選一項，或按 1、2、3",
            17, {360, 542, 480, 42}, muted);
    }
};

const Enemy* duel(const Game& game)
{
    if (const auto* boss = game.boss()) return boss;
    if (const auto* champion = game.champion()) return champion;
    const auto& f = game.fight();
    if (!f.world.scroll().visited || f.record.recovered) return nullptr;
    const auto keeper = std::ranges::find(f.crowd.enemies, Kind::Keeper, &Enemy::kind);
    return keeper == f.crowd.enemies.end() ? nullptr : &*keeper;
}

std::string effectValue(const BattlePieceEffectRow& row)
{
    std::string text = row.quantity;
    if (auto frames = row.durationBudgetFrames ? row.durationBudgetFrames : row.remainingFrames)
    {
        if (!text.empty()) text += "  ";
        text += std::format("{:.1f} 秒", float(*frames)/TickRate);
    }
    if (!row.value.empty())
    {
        if (!text.empty()) text += "  ";
        text += row.value;
    }
    return text;
}

std::string conditions(const Combat& fight, int unitId)
{
    std::string text;
    for (const auto& row : battlePieceEffectRows(fight.battle.runtime(), unitId))
    {
        if (!text.empty()) text += "\n";
        text += std::format("{}    {}", row.name, effectValue(row));
    }
    return text;
}

enum class PauseAction { Resume, Leave, Pack };

class Pause final : public UiScreen<PauseAction>
{
public:
    Pause(const ChessGameContent& content, const Game& game, FrameBudget& budget, bool showEffects) :
        UiScreen(UiLayer::Dialog), game_(game), content_(content), budget_(budget)
    {
        setFocusNavigation(UiFocusDirection::Spatial);
        onBack(resultAction(PauseAction::Resume));
        onShortcut(SDLK_P, resultAction(PauseAction::Resume));
        onShortcut(SDL_GAMEPAD_BUTTON_START, resultAction(PauseAction::Resume));
        onShortcut(SDLK_I,resultAction(PauseAction::Pack));
        onShortcut(SDL_GAMEPAD_BUTTON_NORTH,resultAction(PauseAction::Pack));
        addLoadout(*this, content, game.fight(), {96, 110, 580, 466});
        auto* resume = addChild<Button>("繼續", UiRect{938, 600, 248, 48}, 21, true, Icon::Play);
        resume->onClick(resultAction(PauseAction::Resume));
        resume->focus();
        auto* leave = addChild<Button>("撤離結算", UiRect{96, 600, 200, 48}, 19, false, Icon::Home);
        leave->destructive = true;
        leave->onClick(resultAction(PauseAction::Leave));
        addChild<Button>("行裝",UiRect{314,600,165,48},18,false,Icon::Armor)->onClick(resultAction(PauseAction::Pack));
        quality_ = addChild<Button>(qualityLabel(), Quality, 17, false, Icon::Sliders);
        quality_->onClick([this] {
            budget_.cycle();
            quality_->text = qualityLabel();
        });
        auto* bag = addChild<Button>("珍寶", UiRect{692, 600, 108, 48}, 18, false, Icon::Bag);
        auto* effects = addChild<Button>("戰況", UiRect{812, 600, 108, 48}, 18, false, Icon::Duel);
        const auto select = [this, bag, effects](Tab tab) {
            tab_ = tab_ == tab ? Tab::Stats : tab;
            bag->text = tab_ == Tab::Relics ? "屬性" : "珍寶";
            effects->text = tab_ == Tab::Effects ? "屬性" : "戰況";
        };
        bag->onClick([select] { select(Tab::Relics); });
        effects->onClick([select] { select(Tab::Effects); });
        if (showEffects) select(Tab::Effects);
    }

private:
    const Game& game_;
    const ChessGameContent& content_;
    FrameBudget& budget_;
    static constexpr UiRect Quality{497, 600, 179, 48};
    Button* quality_{};
    enum class Tab { Stats, Relics, Effects };
    Tab tab_{};

    void effects(const Combat& fight) const
    {
        const auto column = [&](int x, const Battle::BattleRuntimeUnitRecord& actor, std::string_view title, Color tint) {
            label(std::string(title), 20, x, 132, tint);
            const auto rows = battlePieceEffectRows(fight.battle.runtime(), actor.id);
            if (rows.empty()) label("暫無狀態", 16, x, 190, muted);
            int y = 174;
            for (const auto& row : rows)
            {
                const Color tone = row.negative ? negative : context;
                panel(x, y, 224, 44, {77, 74, 59, 96});
                asset("chess-status", int(row.icon), {x + 8, y + 10, 24, 24}, false, tone);
                label(row.name, 16, x + 42, y + 4, tone);
                label(effectValue(row), 15, x + 42, y + 23, ink, 177, 1);
                y += 49;
            }
        };
        column(705, *fight.player.unit, Heroes[id(fight.expedition.hero)].name, gold);
        UIRenderer::getInstance()->fillColor(line, 937, 134, 1, 418);
        if (const auto* enemy = duel(game_))
        {
            const auto name = enemy->kind == Kind::Keeper ? "守卷人" : enemy->kind == Kind::Champion ?
                Champions[enemy->style].name : Stages[id(fight.expedition.stage)].boss;
            column(946, *enemy->unit, name, negative);
        }
        else
        {
            label("強敵", 20, 947, 132, negative);
            label("尚未交手", 16, 947, 190, muted);
        }
    }

    const char* qualityLabel() const
    {
        using enum FrameBudget::Mode;
        return budget_.mode() == Automatic ? "畫面 · 自動" : budget_.mode() == Fast ? "畫面 · 流暢" : "畫面 · 精細";
    }

    void drawTopmostOverlay() override
    {
        if (drawHoverPreview()) return;
        if (inspecting(quality_->interaction()))
            preview(Quality, qualityLabel(), "自動模式會依流暢度調整地面光影、天候與遠處動作。切換畫面不影響戰鬥速度。",
                gold, budget_.reduced() ? "目前採用流暢畫面" : "目前採用精細畫面");
    }

    void draw() override
    {
        const auto& f = game_.fight();
        const auto& stats = f.build.stats();
        popupSurface({68, 36, 1144, 640});
        label("暫停", 29, 96, 61, gold);
        const auto sky = f.world.climate(f.frame, f.player.position).sky;
        label(std::format("{}  ·  {}  ·  {}  ·  第 {} 波  ·  {}  {} 級", Stages[id(f.expedition.stage)].name,
            Tiers[id(f.expedition.tier)].name, weatherName(sky), game_.wave(),
            Heroes[id(f.expedition.hero)].name, f.player.level), 18, 196, 68, ink);
        label(std::format("存活 {}    擊破 {}    奇遇 {}", duration(f.record.seconds), f.record.kills,
            f.record.sites), 18, 819, 68, muted);
        panel(688, 110, 498, 466, {26, 24, 22, 228});
        if (tab_ == Tab::Effects) effects(f);
        else if (tab_ == Tab::Relics)
        {
            label("隨身珍寶",22,710,132,gold);
            label(std::format("{} / {}", f.build.relicCount(), RelicLimit),17,1080,137,muted);
            int row{};
            for (int i = 0; i < id(Relic::Count); ++i)
            {
                if (!f.build.has(Relic(i))) continue;
                const int y = 178 + row++ * 63;
                asset("item", Relics[i].item, {714, y, 39, 39});
                label(itemName(content_, Relics[i].item), 17, 772, y, gold);
                label(Relics[i].description, 16, 772, y+23, ink, 383, 2);
            }
            if (!row) centered("探索藏寶匣或擊破精銳，收集珍寶。", 18, {688, 185, 498, 330}, muted);
        }
        else
        {
            const auto& stage = Stages[id(f.expedition.stage)];
            asset("head", stage.bossHead, {706,126,59,59});
            label(stage.boss, 21, 780, 130, gold);
            label(f.record.seconds >= stage.seconds ? "夢主現身" : std::format("{} 現身", duration(stage.seconds)),
                17, 1042, 135, muted);
            label(stage.danger, 17, 780, 162, ink, 380);
            const auto stat = [&](int column, int row, const char* name, const std::string& value) {
                const auto box = UiGeometry::gridCell({708,201,458,138}, row*3+column,3,3,{5,5});
                panel(box, {77, 74, 59, 124});
                label(name, 16, box.x+9, box.y+13, muted);
                const auto tint = !row ? positive : ink;
                label(value, 17, box.x+box.w-11-displayTextAdvance(value,17), box.y+12, tint);
            };
            stat(0,0,"生命",std::format("{}/{}",f.player.unit->vitals.hp,stats.life));
            stat(1,0,"會心",std::format("{}%",stats.critical));
            stat(2,0,"減傷",std::format("{:.0f}%",stats.protection*100));
            stat(0,1,"傷害",std::format("{:.0f}%",stats.power*100));
            stat(1,1,"出招",std::format("{:.0f}%",stats.rate*100));
            stat(2,1,"範圍",std::format("{:.0f}%",stats.size*100));
            stat(0,2,"移速",std::format("{:.0f}",stats.speed));
            stat(1,2,"拾取",std::format("{:.0f}",stats.magnet));
            stat(2,2,"閱歷",std::format("{:.0f}%",stats.experience*100));
            const auto page = f.expedition.page;
            const auto& manuscript = Pages[id(f.expedition.stage)];
            const auto progress = f.record.recovered ? std::format("已尋回「{}」，結算後可攜帶", manuscript.name)
                : f.world.scroll().visited ? "擊敗守卷人，奪回殘卷"
                : f.world.scrollKnown() ? "循青色標記前往藏卷閣" : "尋訪武學碑，查明藏卷閣方位";
            symbol(Icon::Map, {711,365,24,24}, context);
            label(progress, 18, 749, 368, context, 414);
            const bool equipped = page != Stage::Count;
            const auto& shown = equipped ? Pages[id(page)] : manuscript;
            symbol(Icon::BookmarkFilled, {712,411,21,22}, gold);
            label(std::format("{}   {}", equipped ? "已攜帶" : "本境殘卷", shown.name), 19, 749, 414, gold);
            label(shown.technique, 17, 749, 445, ink, 416, 2, 5);
            UIRenderer::getInstance()->fillColor(line, 709, 505, 456, 1);
            symbol(Icon::Duel, {710,526,22,22}, negative);
            label(std::format("強敵  {}",f.record.champions), 16, 741,529,ink);
            symbol(Icon::Formation, {844,526,22,22}, context);
            label(std::format("試煉  {}",f.record.trials), 16, 875,529,ink);
            label(std::format("卷號  {:08X}", f.expedition.seed), 16, 1013, 529, muted);
        }
    }
};

enum class Break { Pause, Effects, Map, Pack, Decision, Finished };

class Arena final : public UiScreen<Break>
{
public:
    Arena(Game& game, const Assets& assets, const ChessGameContent& content, FrameBudget& budget) :
        UiScreen(UiLayer::World), game_(game), assets_(assets), content_(content), budget_(budget),
        renderer_(assets), chart_(game, renderer_.sight())
    {
        setFrame({0, 0, 1280, 720});
        onBack(resultAction(Break::Pause));
        onShortcut(SDLK_P, resultAction(Break::Pause));
        onShortcut(SDL_GAMEPAD_BUTTON_START, resultAction(Break::Pause));
        pause_ = addChild<UiRegion>(PauseArea);
        pause_->onClick(resultAction(Break::Pause));
        leap_ = addChild<UiRegion>(DashArea);
        leap_->onClick([this] { dash_ = true; });
        counter_ = addChild<UiRegion>(CounterArea);
        counter_->onClick([this] { requestCounter(); });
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
        inventory_ = addChild<UiRegion>();
        vitals_ = addChild<UiRegion>(Vitals);
        encounter_ = addChild<UiRegion>();
        inventory_->onClick(resultAction(Break::Pause));
        vitals_->onClick(resultAction(Break::Effects));
        encounter_->onClick([this] { complete(duel(game_) ? Break::Effects : Break::Pause); });
    }

    UiTask<> map(UiFlow& ui)
    {
        if (game_.owns(Artifact::Map)) co_await chart_.open(ui);
        else co_await showChessMessage(ui, "循青色圖記找到繪師的山河圖，即可永久開啟小地圖。", 21);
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
            for (int steps = clock_.advance(dt); steps > 0; --steps)
            {
                game_.tick({move, std::exchange(dash_, false), std::exchange(release_, false)});
                const auto& f = game_.fight();
                if (f.wave && f.wave->age == 1)
                {
                    Audio::getInstance()->playASound(assets_.counter(f.wave->move).sound);
                    lastSound_ = f.frame;
                }
                else if (f.player.lastCast == f.frame && f.frame - lastSound_ >= 12)
                {
                    Audio::getInstance()->playASound(assets_.technique(f.player.casting).sound);
                    lastSound_ = f.frame;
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
    static constexpr UiRect Actions{Right - 224, Bottom - 64, 224, 64};
    static constexpr UiRect CounterArea{Actions.x, Actions.y, Actions.w/2, Actions.h};
    static constexpr UiRect DashArea{Actions.x + CounterArea.w, Actions.y, Actions.w/2, Actions.h};
    Game& game_;
    const Assets& assets_;
    const ChessGameContent& content_;
    FrameBudget& budget_;
    DisplayClock clock_;
    double simulationMs_{}, drawStart_{}, workMs_{};
    Renderer renderer_;
    Chart chart_;
    UiRegion *inventory_{}, *radar_{}, *vitals_{}, *encounter_{};
    UiRegion *pack_{}, *story_{};
    Art hoveredArt_ = Art::Count;
    const Landmark* hoveredSite_{};
    UiRect hoveredBox_{};
    int lastSound_ = -30;
    bool dash_{};
    bool release_{};
    int hintUntil_{};
    bool mouse_{};
    bool touchHints_ = GameUtil::isMobileDevice();
    std::optional<TouchFingerKey> stick_;
    UiPoint origin_{}, pointer_{};
    UiRegion* pause_{};
    UiRegion* leap_{};
    UiRegion* counter_{};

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

    static UiRect withBadges(UiRect box, const Battle::BattleRuntimeUnitRecord& unit)
    {
        if (unit.shield || unit.status.statusShield || !unit.status.statuses.empty()) box.h += 31;
        return box;
    }

    void layout() override
    {
        const auto& f = game_.fight();
        const auto* enemy = duel(game_);
        vitals_->setFrame(withBadges(Vitals, *f.player.unit));
        encounter_->setFrame(enemy ? withBadges(Duel, *enemy->unit) : Timer);
        const UiRect slots{Gutter, Actions.y, 12 + SlotStep * f.build.artCount(), Actions.h};
        inventory_->setFrame(slots);
        pack_->setFrame({slots.x + slots.w, slots.y, 62, slots.h});
        const UiRect radar{PauseArea.x, PauseArea.y + PauseArea.h, PauseArea.w, game_.owns(Artifact::Map) ? 132 : 48};
        radar_->setFrame(radar);
        const auto& legacy = f.expedition.legacy;
        story_->setVisible(legacy.tracked >= 0 && !legacy.stories[legacy.tracked].complete());
        story_->setFrame({radar.x, radar.y + radar.h, radar.w, 42});
    }

    Pointf movement() const
    {
        auto& pads = Engine::getInstance()->gamepads;
        const auto held = [](SDL_Keycode k) { return Engine::checkKeyPress(k); };
        const int horizontal = int(held(SDLK_D) || held(SDLK_RIGHT) || pads.input(SDL_GAMEPAD_BUTTON_DPAD_RIGHT))
            - int(held(SDLK_A) || held(SDLK_LEFT) || pads.input(SDL_GAMEPAD_BUTTON_DPAD_LEFT));
        const int vertical = int(held(SDLK_S) || held(SDLK_DOWN) || pads.input(SDL_GAMEPAD_BUTTON_DPAD_DOWN))
            - int(held(SDLK_W) || held(SDLK_UP) || pads.input(SDL_GAMEPAD_BUTTON_DPAD_UP));
        if (horizontal || vertical) return {float(horizontal), float(vertical)};
        const Pointf stick{pads.input(SDL_GAMEPAD_AXIS_LEFTX) / 32768.f, pads.input(SDL_GAMEPAD_AXIS_LEFTY) / 32768.f};
        if (lengthSquared(stick) > .08f) return stick;
        if (mouse_ || stick_)
        {
            const auto offset = pointer_ - origin_;
            const Pointf aim{offset.x, offset.y / .76f};
            if (lengthSquared(aim) > 10 * 10) return aim;
        }
        return {};
    }

    void requestCounter()
    {
        const auto& f = game_.fight();
        if (f.player.held == Counter::Count) hintUntil_ = f.frame + ticks(2.5f);
        else release_ = true;
    }

    bool onButtonInput(ShortcutKey key, bool pressed, bool repeated) override
    {
        if (pressed) touchHints_ = false;
        if (key == ShortcutKey(SDLK_Q) || key == ShortcutKey(SDL_GAMEPAD_BUTTON_WEST))
        {
            if (pressed && !repeated) requestCounter();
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
            dash_ = release_ = false;
            return PointerResult::Handled;
        }
        if (event.phase == ButtonDown && event.button == SDL_BUTTON_LEFT && event.insidePresent)
        {
            touchHints_ = false;
            mouse_ = true;
            origin_ = {640, 379};
            pointer_ = event.uiPosition;
            return PointerResult::Captured;
        }
        if (mouse_ && event.phase == Motion) pointer_ = event.uiPosition;
        if (event.phase == ButtonUp) mouse_ = false;
        return PointerResult::Ignored;
    }

    TouchPolicy touchPolicy() const override { return TouchPolicy::DirectTouch; }
    void onDirectTouch(const PointerEvent& event) override
    {
        using enum PointerPhase;
        if (event.phase == Cancel && event.cancelScope == TouchCancelScope::All)
        {
            stick_.reset();
            dash_ = release_ = false;
            return;
        }
        if (event.phase == ButtonDown && event.insidePresent)
        {
            touchHints_ = true;
            if (radar_->bounds().contains(event.uiPosition)) complete(Break::Map);
            else if (pack_->bounds().contains(event.uiPosition) || (story_->getVisible() && story_->bounds().contains(event.uiPosition)))
                complete(Break::Pack);
            else if (vitals_->bounds().contains(event.uiPosition)) complete(Break::Effects);
            else if (encounter_->bounds().contains(event.uiPosition)) complete(duel(game_) ? Break::Effects : Break::Pause);
            else if (PauseArea.contains(event.uiPosition) || inventory_->bounds().contains(event.uiPosition)) complete(Break::Pause);
            else if (DashArea.contains(event.uiPosition)) dash_ = true;
            else if (CounterArea.contains(event.uiPosition)) requestCounter();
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
        const auto pointer = PointerInput::instance().logicalPointerUiPosition();
        const bool hover = pointerOver() && !mouse_;
        const auto& trial = game_.trial();
        const auto marker = [&](Source source, Pointf position, const Landmark* site) {
            const auto world = project(position, pos);
            const float dx = world.x - 640, dy = world.y - 379;
            constexpr Table<Source, int> lift{0, 63, 95, 108, 62, 104, 115, 99, 116, 72, 105, 87, 95};
            auto p = world - Pointf{0, site ? float(lift[id(source)]) : 0.f};
            const bool edge = p.x < 30 || p.x > 1250 || p.y < 28 || p.y > 684;
            // The seal or drum circle itself is the cue while on screen.
            if (!site && !edge) return;
            if (edge)
            {
                const bool discovery = source == Source::Map || source == Source::Shrine;
                if (site && (site != target || (fighting && !pin && !discovery) || trial.remaining)) return;
                const float r = 1/std::max(std::abs(dx) / 592, std::abs(dy) / (dy < 0 ? 266 : 222));
                p = {640 + dx*r, 379 + dy*r};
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
            siteBadge(source, box, hot || !site || site == pin || source == Source::Map || source == Source::Shrine);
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
            if (edge || site == pin || distance <= 5)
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

    void badges(const Battle::BattleRuntimeUnitRecord& unit, UiRect anchor, bool right) const
    {
        int edge = right ? anchor.x + anchor.w : anchor.x;
        const int y = anchor.y + anchor.h + 5;
        const auto badge = [&](BattleEffectIcon icon, Color tint, int quantity) {
            const auto digits = quantity ? std::to_string(quantity) : std::string{};
            const int width = quantity ? 32 + displayTextAdvance(digits, 14) : 28;
            const int x = right ? edge - width : edge;
            panel({x, y, width, 26}, {20, 23, 25, 203});
            asset("chess-status", int(icon), {x + 5, y + 4, 18, 18}, false, tint);
            if (quantity) label(digits, 14, x + 26, y + 6, ink);
            edge += right ? -width - 3 : width + 3;
        };
        if (unit.shield) badge(BattleEffectIcon::Shield, context, unit.shield);
        if (unit.status.statusShield) badge(BattleEffectIcon::DamageBlock, exclusive, 0);
        for (const auto& effect : unit.status.statuses)
            badge(battleInspectorStatusIcon(effect.kind), Battle::isNegativeBattleStatus(effect.kind) ? negative : gold,
                effect.stacks > 1 ? effect.stacks : 0);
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
            const auto& stage = Stages[id(f.expedition.stage)];
            const bool keeper = enemy->kind == Kind::Keeper;
            const bool champion = enemy->kind == Kind::Champion;
            const auto name = keeper ? "守卷人" : champion ? Champions[enemy->style].name : stage.boss;
            const auto accent = keeper ? context : enemy->unit->invincible ? gold : negative;
            if (keeper) symbol(Icon::Book, {box.x + 103, box.y + 15, 30, 30}, context);
            else asset("head", enemy->head, {box.x + 94, box.y + 6, 48, 48});
            const int x = box.x + 150, y = box.y + 11;
            const auto phase = keeper ? "奪卷" : champion ? enemy->unit->vitals.hp*2 < enemy->unit->vitals.maxHp ? "狂怒" : "強敵" :
                enemy->unit->invincible ? "護體" : std::format("第 {} 式", enemy->phase+1);
            label(name, 18, x, y, ink);
            label(phase, 15, x + 90, y + 2, accent);
            const auto hp = std::format("{:.0f}%", 100.f*enemy->unit->vitals.hp/enemy->unit->vitals.maxHp);
            const UiRect bar{x, y + 27, box.w - 164, 7};
            label(hp, 16, x + bar.w - displayTextAdvance(hp, 16), y + 2, ink);
            meter(bar, float(enemy->unit->vitals.hp)/enemy->unit->vitals.maxHp, keeper ? context : enemy->unit->invincible ? gold : enemyHealth);
            badges(*enemy->unit, box, true);
            if (enemy->kind == Kind::Boss)
                for (int i : {1, 2}) ui->fillColor(darkLabel, bar.x + i*bar.w/3, bar.y, 2, bar.h);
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
        asset("head", Heroes[id(f.expedition.hero)].head, {Vitals.x + 6, Vitals.y + 6, 52, 52});
        const int x = Vitals.x + 68, width = Vitals.w - 82;
        label(std::format("{} 級", p.level), 16, x, Vitals.y + 10, gold);
        const auto hp = std::format("{} / {}", std::max(p.unit->vitals.hp, 0), maximum);
        label(hp, 17, x + width - displayTextAdvance(hp, 17), Vitals.y + 9, ink);
        meter({x, Vitals.y + 33, width, 8}, float(p.unit->vitals.hp)/maximum, p.unit->vitals.hp*4 < maximum ? enemyHealth : allyHealth);
        meter({x, Vitals.y + 47, width, 4}, p.xp/game_.experienceNeeded(), context);
        badges(*p.unit, Vitals, false);

        const auto slots = inventory_->bounds(), bag = pack_->bounds();
        hudPanel({slots.x, slots.y, slots.w + bag.w, slots.h});
        auto* ui = UIRenderer::getInstance();
        int slot{};
        hoveredArt_ = Art::Count;
        const auto pointer = PointerInput::instance().logicalPointerUiPosition();
        for (int i = 0; i < id(Art::Count); ++i)
        {
            const Art art = Art(i);
            const int rank = f.build.rank(art);
            if (!rank) continue;
            const UiRect cell{slots.x + 10 + slot++ * SlotStep, slots.y + 7, 42, 42};
            asset("item", Arts[i].icon, cell);
            const auto tint = f.build.evolved(art) ? gold : context;
            const bool hot = inventory_->interaction().hovered && UiGeometry::inset(cell, -4).contains(pointer);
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
        symbol(Icon::Bag, {bag.x + 19, bag.y + 9, 24, 24});
        centered(std::format("{} / {}", f.build.relicCount(), RelicLimit), 15,
            {bag.x, bag.y + 36, bag.w, 20}, ink);
        for (int i = 0; i < id(Slot::Count); ++i)
            if (game_.canShip(Slot(i)))
            {
                symbol(Icon::Transfer, {bag.x + 41, bag.y + 6, 15, 15}, positive);
                break;
            }

        hudPanel(Actions);
        ui->fillColor(line, DashArea.x, Actions.y + 11, 1, Actions.h - 22);
        const auto action = [this](UiRegion* region, Icon icon, const std::string& text, const char* key, Color tint) {
            const auto area = region->bounds();
            highlight(region);
            symbol(icon, {area.x + 14, area.y + 19, 26, 26}, tint);
            centered(text, 18, {area.x + 43, area.y + (touchHints_ ? 20 : 8), 57, 23}, tint);
            if (!touchHints_) centered(key, 15, {area.x + 43, area.y + 32, 57, 22}, muted);
        };
        const bool ready = p.held != Counter::Count;
        const auto counterIcon = p.held == Counter::Edge ? Icon::AttackFormFan : Icon::AttackFormRing;
        action(counter_, ready ? counterIcon : Icon::Refresh,
            ready ? Counters[id(p.held)].name : "借招", "Q", ready ? context : muted);
        if (ready) outline(UiGeometry::inset(CounterArea, 3), context);
        action(leap_, Icon::Speed, p.dashDelay ? std::format("{:.1f}", float(p.dashDelay)/TickRate) : "輕功",
            "空白鍵", p.dashDelay ? muted : gold);
        if (p.dashDelay)
            meter({DashArea.x + 12, DashArea.y + 55, DashArea.w - 24, 3},
                1.f - float(p.dashDelay)/f.build.stats().dashDelay, gold);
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
            if (radar_->interaction().hovered) outline(map, gold);
        }
        else
        {
            highlight(radar_);
            const auto delta = f.world.map().position - clock_.sample().position(f.player);
            siteBadge(Source::Map, {radar.x + 10, radar.y + 7, 30, 30});
            label("山河圖", 16, radar.x + 49, radar.y + 14, ink);
            centered(std::format("{} 丈", distanceTo(f.world.map().position, f.player.position)), 15,
                {radar.x + 102, radar.y + 10, 54, 24}, context);
            heading({radar.x + 174.f, radar.y + 22.f}, {delta.x, delta.y*.76f}, 18, context);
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
        if (hoveredArt_ != Art::Count) return previewArt(hoveredBox_, content_, f, hoveredArt_);
        if (hoveredSite_) return previewSite(*hoveredSite_, hoveredBox_, f.player.position);
        if (pause_->interaction().hovered)
        {
            const auto fps = Engine::getInstance()->presentedFps();
            return preview(PauseArea, "暫停", "查看本局屬性與行囊，或撤離結算。", gold,
                fps > 0 ? std::format("Esc   /   P      ·      {:.0f} FPS", fps) : "Esc   /   P");
        }
        if (leap_->interaction().hovered) return preview(DashArea, "輕功", "向前疾行，穿過敵陣時可借一招。牆壁會擋住去路。", gold, "空白鍵");
        if (counter_->interaction().hovered)
        {
            const auto held = f.player.held;
            if (held == Counter::Count)
                return preview(CounterArea, "斗轉星移", "輕功穿過敵人、暗器或落地重擊，借來一招。落地後的護身時間不算。",
                    gold, "只能留一招   ·   按 Q 或點選還招");
            const auto& move = Counters[id(held)];
            return preview(CounterArea, std::format("斗轉星移  ·  {}", move.name), move.description, context,
                "按 Q 或點選還招，閃避時仍可保留。");
        }
        if (inventory_->interaction().hovered) return preview(inventory_->bounds(), "行囊", "查看已習得的武學、內功與珍寶。", gold,
            std::format("內功  {} / {}     珍寶  {} / {}", f.build.manualCount(), ManualLimit, f.build.relicCount(), RelicLimit));
        if (pack_->interaction().hovered) return preview(pack_->bounds(),"隨身行裝","查看裝備、套裝、特質與本境隱聞。取得歸雁令後可將裝備寄回藏兵庫。",
            gold,"I   ·   查看或寄回行裝");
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
            if (!game_.owns(Artifact::Map)) return preview(box, "山河圖", Artifacts[id(Artifact::Map)].clue, context, "拾取後永久開啟小地圖");
            return preview(box, Stages[id(f.expedition.stage)].name, "亮處是視野，暗處是走過的路。紅點是可見的敵人。",
                gold, "M   ·   尋訪奇遇   ·   開圖時暫停計時");
        }
        if (vitals_->interaction().hovered)
        {
            auto details = conditions(f, f.player.unit->id);
            if (!details.empty()) details += "\n";
            details += std::format("閱歷   {:.0f} / {}      拾取玉露可升級", f.player.xp, game_.experienceNeeded());
            return preview(vitals_->bounds(), Heroes[id(f.expedition.hero)].name, Heroes[id(f.expedition.hero)].trait, gold, details);
        }
        if (encounter_->interaction().hovered)
        {
            const auto box = encounter_->bounds();
            const auto& stage = Stages[id(f.expedition.stage)];
            const auto* enemy = duel(game_);
            auto details = enemy ? conditions(f, enemy->unit->id) : std::string{};
            if (!details.empty()) details += "\n";
            if (enemy && enemy->kind == Kind::Keeper)
                return preview(box, "守卷人", Pages[id(f.expedition.stage)].technique, context, details + "擊破後尋回殘卷");
            const bool final = enemy ? enemy->kind == Kind::Boss : game_.nextEncounter() == game_.bossTime();
            const auto& foe = Champions[enemy && !final ? enemy->style : game_.championStyle(game_.nextEncounter())];
            const auto sky = f.world.climate(f.frame, f.player.position).sky;
            return preview(box, std::format("{}  ·  {}", enemy ? "交戰中" : "下一戰", final ? stage.boss : foe.name),
                final ? stage.danger : foe.hint, negative, details + std::format("{}  ·  第{}波  ·  夢主 {} 現身",
                    weatherName(sky), game_.wave(), duration(stage.seconds)));
        }
    }

    void draw() override
    {
        const auto& f = game_.fight();
        const auto* enemy = duel(game_);
        markers(f, enemy != nullptr);
        encounter(f, enemy);
        kit(f);
        navigation(f);
        std::string message;
        if (game_.notice() != Notice::None)
        {
            constexpr std::array notices{"", "破陣成功，獲得寶匣", "試煉時間已盡", "墨影合圍，準備突圍",
                "精銳現身，擊破可得寶匣", "夢主現身", "雪蓮護命，重回戰場", "武學與內功融會貫通", "珍寶入手",
                "歇腳回復四分之一生命，吸取全場玉露", "已臻圓滿，折為 8 點基礎悟性", "百尺竿頭，本局傷害 +5%",
                "碑上刻有路引，循青色標記前往藏卷閣", "守卷人現身，擊破青圈中的敵人奪回殘卷", "尋回天書殘卷，結算後可在選單攜帶",
                "截路陣將至，向兩側閃避", "強敵現身，留意殺招", "擊破強敵，基礎悟性 +8", "踏中鐘印，尋找下一道印記",
                "拾得山河圖   ·   按 M 開啟地圖", "取得歸雁令   ·   按 I 可寄回一件裝備", "驛使相助   ·   本局多寄一件",
                "取得尋龍羅盤   ·   探明近處的藏兵閣與歸雁驛", "無名祠已現   ·   循粉色標記入祠", "悟得兩式祕傳，結算後永久保留",
                "裝備已穿戴   ·   按 I 查看行裝", "淬鍊完成，裝備品級提升", "已交付驛使，結算後入庫", "招式分支已選定", "領悟新特質"};
            static_assert(notices.size() == id(Notice::Trait) + 1);
            message = notices[id(game_.notice())];
        }
        else if (f.player.held != Counter::Count && !f.returns && f.player.borrowedThisDash && f.player.dashDelay)
            message = std::format("借得「{}」   ·   按 Q 或點選還招", Counters[id(f.player.held)].name);
        else if (hintUntil_ > f.frame && f.player.held == Counter::Count) message = "以輕功穿過敵人或暗器，借來一招";
        else if (f.frame < ticks(4)) message = "自動出招   ·   拾取玉露升級";
        else if (f.frame < ticks(8)) message = game_.owns(Artifact::Map) ? "循燈入門   ·   點選小地圖追蹤奇遇" :
            "循青色圖記取回山河圖   ·   永久開啟小地圖";
        if (!message.empty())
        {
            const int w = displayTextAdvance(message, 17) + 44;
            const UiRect box{640-w/2, 657, w, 38};
            panel(box, Backdrop);
            centered(message, 17, box, ink);
        }
        if (stick_)
        {
            const auto delta = pointer_ - origin_;
            const float scale = 48.f / std::max(48.f, pointer_.distanceTo(origin_));
            outline({int(origin_.x) - 55, int(origin_.y) - 55, 110, 110}, gold, 55);
            const int x = int(origin_.x + delta.x * scale), y = int(origin_.y + delta.y * scale);
            UIRenderer::getInstance()->fillRoundedRect(gold, x - 16, y - 16, 32, 32, 16);
        }
        workMs_ = simulationMs_ + (Engine::getTicks() - drawStart_);
    }
};
}

UiTask<> play(UiFlow& ui, Game& game, const ChessGameContent& content, const Assets& assets, FrameBudget& budget)
{
    Arena arena(game, assets, content, budget);
    while (game.outcome() == Outcome::Playing)
    {
        auto reason = co_await ui.run(arena, arena.simulate(ui));
        if (reason == Break::Finished) break;
        auto background = ui.openWithoutInput(arena);
        if (reason == Break::Pack)
        {
            co_await inspectPack(ui,game,content);
            continue;
        }
        if (reason == Break::Map)
        {
            co_await arena.map(ui);
            continue;
        }
        for (;;)
        {
            if (reason == Break::Pause || reason == Break::Effects)
            {
                Pause pause(content, game, budget, reason == Break::Effects);
                const auto action = co_await ui.run(pause);
                if (action == PauseAction::Pack)
                {
                    co_await inspectPack(ui,game,content);
                    continue;
                }
                if (action == PauseAction::Leave)
                {
                    ChessConfirmation prompt{.title = "此刻撤離？", .accept = "撤離結算",
                        .description = "本局立即結束。保留一半基礎悟性、成就與奇物。尚未寄回的新裝不會入庫。", .destructive = true};
                    if (!co_await confirmChessAction(ui, std::move(prompt))) continue;
                    game.retreat();
                    break;
                }
            }
            if (!game.offer()) break;
            Choices choices(content, game);
            const int selected = co_await ui.run(choices);
            if (selected < 0) reason = Break::Pause;
            else
            {
                if (selected == 3) game.passEquipment();
                else game.choose(selected);
                playChessUpgradeSound();
                reason = Break::Decision;
            }
        }
    }
}
} // namespace KysChess::Swarm
