#include "SwarmChoices.h"

#include "Button.h"
#include "SwarmInspection.h"
#include "SwarmPause.h"
#include "SwarmUi.h"
#include "UiFlow.h"
#include "UiGeometry.h"

#include <algorithm>
#include <format>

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

GiftText describe(const ChessGameContent& content, const Build& build, const Build& projected, Choice choice, Source source)
{
    const int i = choice.key;
    switch (choice.gift)
    {
    case Gift::Technique:
    {
        const Art art = Art(i);
        const auto& spec = Arts[i];
        const auto rank = build.rank(art);
        const auto next = projected.rank(art);
        const bool ready = build.rank(spec.pair) > 0;
        const bool mastered = build.evolved(art);
        const bool evolve = projected.evolved(art);
        const auto caption = evolve ? std::format("{}\n{}", mastered ? artName(content,art) : spec.ultimate, spec.bonus)
            : std::format("{} 重配{}\n可悟「{}」", build.masteryRank(), itemName(content, Manuals[id(spec.pair)].item), spec.ultimate);
        return {mastered ? "精進絕學" : evolve ? "悟出絕學" : rank < FormRank && next >= FormRank ? "可選招式分支" : rank ? "精進武學" : "新武學",
            std::format("{}  {} 重", mastered ? spec.ultimate : artName(content, art), next), spec.icon,
            std::format("{}\n威力 {}  ·  間隔 {:.2f} 秒", spec.description, projected.damage(art,next),
                float(projected.cooldown(art,next)) / TickRate),
            caption, ready ? gold : context};
    }
    case Gift::Inner:
    {
        const Manual manual = Manual(i);
        const auto rank = build.rank(manual);
        const auto& spec = Manuals[i];
        const auto art = pairedArt(manual);
        const auto& pair = Arts[id(art)];
        const bool evolve = projected.evolved(art) && !build.evolved(art);
        return {evolve ? "悟出絕學" : rank ? "精進內功" : "新內功",
            std::format("{}  {} 重", itemName(content, spec.item), projected.rank(manual)), spec.item,
            spec.description, projected.evolved(art) ? std::format("{}\n{}", pair.ultimate, pair.bonus)
                : std::format("配 {} 重{}\n可悟「{}」", build.masteryRank(), artName(content, art), pair.ultimate),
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
    Choices(const ChessGameContent& content, Game& game, FrameBudget& budget) : game_(game), content_(content)
    {
        setFocusNavigation(UiFocusDirection::Spatial);
        const auto& offer = *game.offer();
        for (int i = 0; i < offer.count; ++i)
        {
            cards_[i] = addChild<UiRegion>();
            cards_[i]->onClick(resultAction(i));
            onShortcut(SDL_Keycode(SDLK_1 + i), resultAction(i));
        }
        for (int i = 0; i < offer.count; ++i)
        {
            const auto box = cell(i);
            eyes_[i] = addChild<Button>("", UiRect{box.x,box.y+302,box.w,50}, 17, false, Icon::Eye);
            eyes_[i]->onClick([this,i](UiFlow ui) {
                return previewChoice(ui, content_, game_.fight(), game_.offer()->cards[i]);
            });
        }
        cards_[0]->focus();
        if (offer.cards[0].gift == Gift::Gear)
        {
            addChild<Button>("保留原裝   ·   悟性 +8    4", UiRect{482,563,316,48}, 17, false, Icon::Armor)
                ->onClick(resultAction(3));
            onShortcut(SDLK_4,resultAction(3));
        }
        reroll_ = addChild<Button>("", UiRect{894,563,264,48}, 18, false, Icon::Refresh);
        const UiAction reroll = [this] { if (game_.reroll()) updateCards(); };
        reroll_->onClick(reroll);
        onShortcut(SDLK_R, reroll);
        onBack([this,&budget](UiFlow ui) -> UiTask<> {
            co_await pauseRun(ui, game_, content_, budget);
            if (game_.outcome() != Outcome::Playing) complete(-1);
        });
        onShortcut(SDLK_P, backAction());
        onShortcut(SDL_GAMEPAD_BUTTON_START, backAction());
        addChild<Button>("暫停", UiRect{122,563,166,48}, 18, false, Icon::Pause)->onClick(backAction());
        updateCards();
    }

private:
    Game& game_;
    const ChessGameContent& content_;
    std::array<UiRegion*, 3> cards_{};
    std::array<Button*, 3> eyes_{};
    std::array<GiftText, 3> descriptions_{};
    std::array<std::vector<const TechniqueLink*>, 3> unlocks_;
    Button* reroll_{};

    static UiRect cell(int i)
    {
        return UiGeometry::gridCell({122,178,1036,352}, i, 3, 1, {16,0});
    }

    void updateCards()
    {
        const auto& f = game_.fight();
        const auto& offer = *game_.offer();
        reroll_->setEnabled(f.build.canReroll(offer));
        reroll_->text = std::format("重選    R     × {}", f.build.rerolls());
        for (int i = 0; i < offer.count; ++i)
        {
            const auto choice = offer.cards[i];
            auto box = cell(i);
            const bool study = canStudy(choice.gift);
            auto next = f.build;
            if (study) next.take(choice);
            descriptions_[i] = describe(content_, f.build, next, choice, offer.source);
            eyes_[i]->setVisible(study);
            if (study) box.h = 294;
            cards_[i]->setFrame(box);
            auto& learned = unlocks_[i];
            learned.clear();
            if (!study) continue;
            for (const auto& link : f.techniques())
                if (link.unlocked(next) && !link.unlocked(f.build)) learned.push_back(&link);
            eyes_[i]->text = learned.empty() ? "查看詳情" : learned.size() == 1 ?
                std::format("新戰訣   ·   {}", learned.front()->name) : std::format("查看新戰訣    × {}", learned.size());
            eyes_[i]->action = !learned.empty();
        }
    }

    void drawTopmostOverlay() override
    {
        for (int i = 0; i < game_.offer()->count; ++i)
        {
            if (!eyes_[i]->getVisible() || !inspecting(eyes_[i]->interaction())) continue;
            const auto& learned = unlocks_[i];
            if (learned.empty())
                return preview(eyes_[i]->bounds(), "選取預覽", "查看取得後的效果，返回時仍可挑選其他獎勵。", context);
            const auto& first = *learned.front();
            return preview(eyes_[i]->bounds(), first.name, first.description, positive,
                learned.size() > 1 ? std::format("點選查看全部 {} 項新戰訣", learned.size()) : "點選查看領悟條件與招式");
        }
    }

    void card(int i) const
    {
        const auto& f = game_.fight();
        const auto& offer = *game_.offer();
        const auto box = cards_[i]->bounds();
        const auto state = cards_[i]->interaction();
        const auto choice = offer.cards[i];
        const auto& description = descriptions_[i];
        const auto accent = description.accent;
        panel(box, panelFill);
        controlSurface(box, state);
        outline(box, inspecting(state) ? accent : line);
        const UiRect key{box.x+16,box.y+15,28,28};
        outline(key,line);
        centered(std::to_string(i+1), 16, key, muted);
        centered(description.category, 17, {box.x,box.y+13,box.w,31}, accent);
        const UiRect picture{box.x+(box.w-62)/2, box.y+50, 62, 62};
        if (choice.gift == Gift::Form)
            symbol(formIcon(Art(choice.key),Form(choice.ranks)), UiGeometry::inset(picture,5), accent);
        else asset("item", description.icon, picture);
        centered(description.name, 22, {box.x+10,box.y+121,box.w-20,30}, ink);
        label(description.description, 18, box.x+22,box.y+161,ink,box.w-44,3,4);
        if (choice.gift == Gift::Gear || choice.gift == Gift::Temper)
        {
            const auto gear = Gear(choice.key);
            const int rank = std::max(f.expedition.legacy.ranks[choice.key],f.record.finds.shipped[choice.key]);
            const bool upgrade = choice.ranks > rank;
            symbol(upgrade ? Icon::Spark : Icon::BookmarkFilled,{box.x+box.w-42,box.y+18,18,18},upgrade ? gold : muted);
            const auto old = f.build.worn(slotOf(gear));
            const auto before = old ? f.build.pieces(suitOf(old.gear)) : 0;
            if (before >= 2 && suitOf(old.gear) != suitOf(gear))
                label(std::format("失去{}{}件效果",Suits[id(suitOf(old.gear))].name,before),16,
                    box.x+22,box.y+230,negative);
        }
        const int footer = box.y+box.h-68;
        UIRenderer::getInstance()->fillColor(line, box.x+22, footer, box.w-44, 1);
        if (choice.gift == Gift::Technique || choice.gift == Gift::Inner)
        {
            const bool technique = choice.gift == Gift::Technique;
            const auto& art = Arts[technique ? choice.key : id(pairedArt(Manual(choice.key)))];
            const int partner = technique ? Manuals[id(art.pair)].item : art.icon;
            const int limit = technique ? ArtMax : ManualMax;
            const int rank = technique ? f.build.rank(Art(choice.key)) : f.build.rank(Manual(choice.key));
            for (int n = 0; n < limit; ++n)
            {
                const auto shade = n < rank ? muted : n < rank+choice.ranks ? accent : line;
                const int x = box.x+box.w-17-12*(limit-n);
                UIRenderer::getInstance()->fillRoundedRect(shade, x, box.y+25, 9, 6, 2);
            }
            asset("item", partner, {box.x+22, footer+17, 34, 34});
        }
        else
        {
            const auto icon = choice.gift == Gift::Challenge ? siteStyle(offer.source).icon : choice.gift == Gift::Form ? Icon::Link :
                choice.gift == Gift::Gear || choice.gift == Gift::Temper ? Icon::TagEquipment :
                choice.gift == Gift::Trait ? Icon::TagTalentEquipment :
                choice.gift == Gift::Treasure ? Icon::Bag : Icon::Spark;
            symbol(icon, {box.x+24,footer+20,28,28}, accent);
        }
        const auto& extra = description.extra;
        const bool single = !extra.contains('\n') && displayTextAdvance(extra, 16) <= box.w-88;
        label(extra, 16, box.x+68, footer + (single ? 26 : 15), accent, box.w-88, 2, 5);
    }

    void draw() override
    {
        const auto& f = game_.fight();
        const auto& offer = *game_.offer();
        inspectionSurface({94,84,1092,552});
        const auto first = offer.cards[0];
        const bool branch = first.gift == Gift::Form;
        const bool trait = first.gift == Gift::Trait;
        if (branch) asset("item",Arts[first.key].icon,{124,109,44,44});
        else if (trait) symbol(Icon::TagTalentEquipment, {124,109,44,44},positive);
        else siteBadge(offer.source, {124,109,44,44});
        label(branch ? "招式分支" : trait ? "選擇特質" : siteName(offer.source), 26, 183, 118, ink);
        label(branch ? artName(content_,Art(first.key)) : std::format("{} 級", f.player.level), 18, 320, 124, muted);
        for (int i = 0; i < 3; ++i)
        {
            const auto info = sectionInfo(f.build, Section(i));
            controlLabel({615+112*i,108,112,46}, std::format("{} / {}",info.count,info.limit), 17, ink, info.icon, info.tint);
        }
        controlLabel({960,108,198,46}, std::format("{} / {}",f.player.unit->vitals.hp,f.build.stats().life),
            17, ink, Icon::Cultivation, positive);
        for (int i = 0; i < offer.count; ++i) card(i);
        if (offer.count == 2)
        {
            const auto box = cell(2);
            const auto stage = secretFor(Art(first.key));
            panel(box, panelFill);
            centered("未傳之式", 17, {box.x,box.y+13,box.w,31}, muted);
            symbol(Icon::Lock, {int(box.center().x)-23,box.y+57,46,46}, muted);
            centered(Stages[id(stage)].name, 22, {box.x,box.y+121,box.w,30}, exclusive);
            label(Secrets[id(stage)].rumor, 18, box.x+22,box.y+164,ink,box.w-44,3,5);
            controlLabel({box.x,box.y+283,box.w,68}, "解開隱聞，尋訪無名祠", 16, exclusive, Icon::Ultimate, exclusive);
        }
        if (first.gift != Gift::Gear)
            centered(branch ? "本局只能選一式，領悟絕學後仍然生效" : offer.count == 3 ? "點選一項，或按 1、2、3" : "點選一項",
                17, {360,563,480,48}, muted);
    }
};
} // namespace

UiTask<> chooseReward(UiFlow ui, Game& game, const ChessGameContent& content, FrameBudget& budget)
{
    Choices choices(content, game, budget);
    const int selected = co_await ui.run(choices);
    if (selected < 0) co_return;
    if (selected == 3) game.passEquipment();
    else game.choose(selected);
}
} // namespace KysChess::Swarm
