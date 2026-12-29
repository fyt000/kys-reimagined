#include "SwarmCollection.h"

#include "Button.h"
#include "ChessUiCommon.h"
#include "SwarmUi.h"
#include "UiFlow.h"
#include "UiGeometry.h"

#include <format>

namespace KysChess::Swarm
{
namespace
{
using namespace ChessUiStyle;
constexpr Color Back{22, 24, 23, 222};
constexpr Color Selected{61, 55, 38, 202};
constexpr UiRect Sheet{66, 34, 1148, 648};

void divider(int x, int y, int w)
{
    UIRenderer::getInstance()->fillColor(line, x, y, w, 1);
}

int wornCount(const Legacy& collection, Suit suit)
{
    int count{};
    for (int i = 0; i < id(Slot::Count); ++i)
        count += collection.equipped(Slot(i)).gear == pieceOf(suit,Slot(i));
    return count;
}

class Wardrobe final : public UiScreen<bool>
{
public:
    Wardrobe(Legacy& collection, const Catalog& content) :
        UiScreen(UiLayer::Dialog), collection_(collection), content_(content)
    {
        setFocusNavigation(UiFocusDirection::Spatial);
        onBack(resultAction(false));
        for (int i = 0; i < id(Gear::Count); ++i)
        {
            const auto box = UiGeometry::gridCell({196, 162, 598, 408}, i, 3, 4, {10,10});
            auto* cell = cells_[i] = addChild<UiRegion>(box);
            cell->onClick([this,i] {
                current_ = Gear(i);
                collection_.equip(current_);
            });
        }
        addChild<Button>("取消", UiRect{822, 603, 152, 49}, 18, false, Icon::Left)->onClick(resultAction(false));
        auto* apply = addChild<Button>("整裝完畢", UiRect{989, 603, 197, 49}, 18, true, Icon::Armor);
        apply->onClick(resultAction(true));
        apply->focus();
        const auto first = std::ranges::find_if(collection_.ranks, [](int grade) { return grade > 0; });
        if (first != collection_.ranks.end()) current_ = Gear(first-collection_.ranks.begin());
    }

private:
    Legacy& collection_;
    const Catalog& content_;
    Table<Gear,UiRegion*> cells_{};
    Gear current_{};

    void draw() override
    {
        popupSurface(Sheet);
        symbol(Icon::Armor, {94,64,31,31});
        label("藏兵庫",29,139,63,gold);
        label(std::format("已收藏   {} / {}",collection_.collected(),id(Gear::Count)),18,277,72,context);
        label("每欄可穿戴一件，所有俠客共用",17,546,73,muted);
        for (int i = 0; i < id(Slot::Count); ++i)
        {
            const auto box = cells_[i]->bounds();
            centered(SlotNames[i],19,{box.x,115,box.w,38},gold);
        }
        auto current = current_;
        for (int i = 0; i < id(Gear::Count); ++i)
        {
            const auto piece = Gear(i);
            auto state = cells_[i]->interaction();
            if (inspecting(state)) current = piece;
            state.selected = collection_.equipped(slotOf(piece)).gear == piece;
            const auto box = cells_[i]->bounds();
            const auto grade = collection_.ranks[i];
            const auto& spec = Equipment[i];
            if (slotOf(piece) == Slot::Weapon)
            {
                const auto suit = suitOf(piece);
                const int count = wornCount(collection_,suit);
                centered(Suits[id(suit)].name,19,{92,box.y+19,93,30},count >= 2 ? gold : ink);
                centered(std::format("{} / 3",count),16,{92,box.y+52,93,24},count >= 2 ? positive : muted);
            }
            panel(box,state.selected ? Selected : Back);
            controlSurface(box,state);
            const UiRect picture{box.x+12,box.y+17,52,52};
            asset("item", content_.item(spec.item).iconId, picture, false,
                grade ? std::nullopt : std::optional{Color{150, 150, 150, 172}});
            label(content_.item(spec.item).name,17,box.x+73,box.y+23,grade ? ink : muted,box.w-77);
            if (grade) rankMarks(box.x+74,box.y+57,grade);
            else symbol(Icon::Lock,{box.x+74,box.y+49,17,18},muted);
            if (state.selected) symbol(Icon::BookmarkFilled,{box.x+box.w-29,box.y+48,19,20});
            outline(box,inspecting(state) ? ink : state.selected ? gold : line);
        }
        const auto& spec = Equipment[id(current)];
        const auto grade = collection_.ranks[id(current)];
        const auto suit = suitOf(current);
        const int count = wornCount(collection_,suit);
        const auto& set = Suits[id(suit)];
        panel(815,116,370,454,Back);
        asset("item",content_.item(spec.item).iconId,{837,139,70,70});
        label(content_.item(spec.item).name,23,927,148,ink,237);
        const bool equipped = collection_.equipped(slotOf(current)).gear == current;
        label(grade ? std::format("{}    ·    {}",GradeNames[grade],equipped ? "已穿戴" : "可穿戴") : "尚未收藏",
            17,927,183,gradeTint(grade));
        label(gearEffect({current,std::max(grade,1)}),18,837,228,ink,320,2,5);
        divider(837,284,325);
        symbol(Icon::Link,{837,301,21,21},gold);
        label(std::format("{}    {} / 3",set.name,count),20,868,302,gold);
        for (int i = 2; i <= 3; ++i)
        {
            const int y = 344+(i-2)*53;
            symbol(count >= i ? Icon::Spark : Icon::Lock,{837,y+1,19,19},count >= i ? positive : muted);
            label(std::format("{}件   {}",i,i == 2 ? set.pair : set.full),16,868,y,count >= i ? positive : ink,294,2,5);
        }
        divider(837,452,325);
        const auto pairing = pairingOf(current);
        const auto& pair = Pairings[id(pairing)];
        const int collected = collection_.collected();
        if (pair.unlocked(collected))
        {
            const bool active = pairing == activePairing(collected, [this](Slot slot) { return collection_.equipped(slot); });
            symbol(Icon::Link,{837,469,20,20},active ? positive : context);
            label(pairingTitle(current,active),17,868,470,active ? positive : context,294);
            label(pair.effect,16,837,507,ink,325,2,5);
        }
        else
        {
            symbol(Icon::Lock,{837,469,20,20},muted);
            label(std::format("收藏 {} 種裝備後開啟此物的混搭",pair.required),17,868,470,context,294);
            label(grade ? "混搭可與同套兩件的效果同時生效。" :
                "在藏兵閣或強敵身上尋得。取回歸雁令後，可在戰場的行裝中寄回。",16,837,507,muted,325,2,5);
        }
        label("點選即可穿戴或卸下。破卷可多帶回一件裝備，同款只保留最高品級。",17,94,620,muted);
    }
};

class Stories final : public UiScreen<bool>
{
public:
    Stories(Legacy& collection, Stage stage, const Catalog& content)
        : UiScreen(UiLayer::Dialog), collection_(collection), content_(content),
          quest_(std::max(0,collection.tracked)), stage_(id(stage))
    {
        setFocusNavigation(UiFocusDirection::Spatial);
        onBack(resultAction(false));
        tasks_ = addChild<Button>("江湖帖",UiRect{94,57,160,46},19,false,Icon::Flag);
        tasks_->onClick([this] { rumors_ = false; });
        secrets_ = addChild<Button>("八境隱聞",UiRect{264,57,180,46},19,false,Icon::Ultimate);
        secrets_->onClick([this] { rumors_ = true; });
        for (int i = 0; i < int(cells_.size()); ++i)
        {
            auto* card = cells_[i] = addChild<UiRegion>();
            card->onClick([this,i] { (rumors_ ? stage_ : quest_) = i; });
        }
        track_ = addChild<Button>("追蹤此帖",UiRect{805,451,353,48},18,false,Icon::Flag);
        track_->onClick([this] { collection_.tracked = collection_.tracked == quest_ ? -1 : quest_; });
        for (int i = 0; i < id(Artifact::Count); ++i)
        {
            const auto& item = Artifacts[i];
            const auto box = UiGeometry::gridCell({95,557,812,78},i,3,1,{10,0});
            const bool found = collection.owns(Artifact(i));
            const auto clue = collection.nextArtifact();
            if (found || clue == Artifact(i))
                items_[i] = addHint(*this,box,item.name,item.effect,found ? gold : context,found ? "已尋回，所有俠客共用" : item.clue);
            else
                items_[i] = addHint(*this,box,item.name,
                    std::format("尋回{}並結算，繪師才會留下下一件奇物的線索。", Artifacts[id(clue)].name), muted);
        }
        auto* back = addChild<Button>("完成",UiRect{953,571,232,50},19,true,Icon::Left);
        back->onClick(resultAction(true));
        back->focus();
    }

private:
    Legacy& collection_;
    const Catalog& content_;
    int quest_, stage_;
    bool rumors_{};
    Table<Stage,UiRegion*> cells_{};
    Table<Artifact,UiRegion*> items_{};
    Button *tasks_{}, *secrets_{}, *track_{};

    void layout() override
    {
        tasks_->selected = !rumors_;
        secrets_->selected = rumors_;
        const int count = rumors_ ? id(Stage::Count) : id(Quest::Count);
        for (int i = 0; i < int(cells_.size()); ++i)
        {
            cells_[i]->setVisible(i < count);
            if (i < count) cells_[i]->setFrame(UiGeometry::gridCell({95,128,668,395},i,2,count/2,{11,rumors_ ? 9 : 12}));
        }
        track_->setVisible(!rumors_);
        const bool done = collection_.stories[quest_].complete();
        track_->setEnabled(!done && !rumors_);
        track_->text = done ? "已結緣" : collection_.tracked == quest_ ? "取消追蹤" : "追蹤此帖";
    }

    void drawTopmostOverlay() override { drawHoverPreview(); }

    void drawTask(int i, UiRect box) const
    {
        const auto& chapter = collection_.stories[i];
        const auto& quest = Quests[i];
        const auto& unlock = Traits[id(quest.teaches)];
        const bool done = chapter.complete();
        asset("chess-magic-icons",content_.traitSkill(quest.teaches).IconID,{box.x+14,box.y+14,44,44});
        label(quest.name,20,box.x+72,box.y+16,done ? gold : ink);
        label(std::format("{} / 3 章",chapter.step),15,box.x+72,box.y+44,muted);
        if (done || collection_.tracked == i)
            symbol(done ? Icon::Victory : Icon::Flag,{box.x+box.w-42,box.y+17,24,24},done ? gold : context);
        label(done ? std::format("已習得「{}」",unlock.name) : quest.tasks[chapter.step].text,
            16,box.x+15,box.y+74,done ? positive : ink,box.w-30);
        const float ratio = done ? 1.f : float(chapter.progress)/quest.tasks[chapter.step].target;
        meter({box.x+15,box.y+102,box.w-30,5},ratio,done ? gold : context);
    }

    void drawChapter() const
    {
        const auto& quest = Quests[quest_];
        const auto& chapter = collection_.stories[quest_];
        const auto& trait = Traits[id(quest.teaches)];
        label(quest.name,24,805,148,gold);
        for (int i = 0; i < Chapters; ++i)
        {
            const auto& task = quest.tasks[i];
            const int y = 193+i*51;
            const auto color = i < chapter.step ? positive : i == chapter.step ? ink : muted;
            symbol(i < chapter.step ? Icon::Victory : i == chapter.step ? Icon::Flag : Icon::Lock,{805,y+1,18,18},color);
            label(task.text,16,833,y,color,322);
            std::string detail = i == chapter.step ? std::format("{}{} / {}    ·    ",
                task.cumulative ? "累計 " : task.target > 1 ? "最佳 " : "", chapter.progress,task.target) : "";
            detail += std::format("悟性 +{}",ChapterRewards[i]);
            label(detail,15,833,y+21,muted);
        }
        divider(805,346,352);
        label(std::format("特質   ·   {}",trait.name),18,805,362,positive);
        label(trait.effect,16,805,392,ink,350,2,4);
    }

    void drawRumor() const
    {
        const auto& secret = Secrets[stage_];
        const bool found = collection_.knows(Stage(stage_));
        label(found ? secret.name : "未解之謎",23,805,150,exclusive);
        label(found ? secret.answer : secret.rumor,17,805,193,ink,350,2,6);
        divider(805,251,349);
        label(found ? "已習得祕傳" : "無名祠中有兩式祕傳",18,805,270,gold);
        for (int i = 0; i < 2; ++i)
        {
            const auto art = secretArts(Stage(stage_))[i];
            const auto& form = formInfo(art,Form::Hidden);
            const int y = 309+i*93;
            asset("chess-magic-icons",content_.move(art).IconID,{805,y,40,40});
            label(content_.move(art).Name,17,860,y,ink);
            label(found ? form.name : "？？",17,1078,y,exclusive);
            label(found ? form.effect : "循隱聞行事，再入祠參悟。",16,860,y+26,muted,295,2,4);
        }
    }

    void draw() override
    {
        popupSurface(Sheet);
        label(rumors_ ? "解謎後循粉色標記入祠。首次尋回祕傳可得 50 悟性。" :
            "所有帖子同時生效，每帖每局可完成一章。追蹤只影響戰場提示。",16,482,74,muted);
        for (int i = 0; i < int(cells_.size()); ++i)
        {
            if (!cells_[i]->getVisible()) continue;
            auto state = cells_[i]->interaction();
            const auto box = cells_[i]->bounds();
            state.selected = i == (rumors_ ? stage_ : quest_);
            panel(box,state.selected ? Selected : Back);
            if (rumors_)
            {
                const bool found = collection_.knows(Stage(i));
                auto* ui = UIRenderer::getInstance();
                ui->pushClip({box.x,box.y,box.w,38});
                asset("chess-stage-strips",Stages[i].strip,{box.x,box.y-6,box.w,50});
                ui->fillColor({12,18,20,127},box.x,box.y,box.w,38);
                ui->popClip();
                label(Stages[i].name,20,box.x+16,box.y+9,ink);
                symbol(found ? Icon::Victory : Icon::Search,{box.x+box.w-39,box.y+7,24,24},found ? gold : ink);
                label(found ? Secrets[i].name : Secrets[i].rumor,16,box.x+16,box.y+46,found ? exclusive : ink,box.w-32,2,4);
            }
            else drawTask(i,box);
            controlSurface(box,state);
            outline(box,state.selected ? gold : inspecting(state) ? ink : line);
        }
        panel(781,128,404,395,Back);
        if (rumors_) drawRumor();
        else drawChapter();
        for (int i = 0; i < id(Artifact::Count); ++i)
        {
            const bool found = collection_.owns(Artifact(i));
            const auto& relic = Artifacts[i];
            const auto box = items_[i]->bounds();
            panel(box,Back);
            asset("item",content_.item(relic.icon).iconId,{box.x+13,box.y+15,47,47});
            label(relic.name,18,box.x+75,box.y+17,found ? gold : ink);
            const bool available = collection_.nextArtifact() == Artifact(i);
            label(found ? "永久生效" : available ? "查看線索" : "線索未現",15,box.x+75,box.y+46,
                found ? positive : available ? context : muted);
            symbol(found ? Icon::Spark : Icon::Lock,{box.x+box.w-39,box.y+29,21,21},found ? gold : muted);
            controlSurface(box,items_[i]->interaction());
        }
    }
};

// The dispatch is a deliberate trade. A new copy remains in the collection
// even on a loss, but immediately stops contributing to the live build.
class Pack final : public UiScreen<Slot>
{
public:
    Pack(const Game& game) : game_(game), content_(game.fight().catalog)
    {
        setFocusNavigation(UiFocusDirection::Spatial);
        onBack(resultAction(Slot::Count));
        onShortcut(SDLK_I,resultAction(Slot::Count));
        onShortcut(SDL_GAMEPAD_BUTTON_NORTH,resultAction(Slot::Count));
        const auto& build = game.fight().build;
        for (int i = 0; i < id(Slot::Count); ++i)
        {
            const auto slot = Slot(i);
            const auto piece = build.worn(slot);
            const auto box = row(i);
            if (piece)
            {
                const auto& suit = Suits[id(suitOf(piece.gear))];
                auto note = std::format("{}   ·   兩件  {}\n三件  {}",suit.name,suit.pair,suit.full);
                const auto pairing = pairingOf(piece.gear);
                const auto& pair = Pairings[id(pairing)];
                if (pair.unlocked(game.fight().expedition.legacy.collected()))
                    note += std::format("\n{}\n{}",pairingTitle(piece.gear,build.pairing() == pairing),pair.effect);
                addHint(*this,{box.x,box.y,box.w-137,box.h},gearName(content_,piece),gearEffect(piece),gradeTint(piece.rank),
                    std::move(note));
            }
            if (game.canShip(slot))
            {
                auto* send = addChild<Button>("寄回",UiRect{box.x+box.w-127,box.y+31,111,45},17,false,Icon::Transfer);
                send->onClick(resultAction(slot));
            }
        }
        for (int i = 0; i < int(TraitLevels.size()); ++i)
        {
            const auto value = build.trait(i);
            if (value == Trait::Count) continue;
            const auto& spec = Traits[id(value)];
            addHint(*this,traitRow(i),spec.name,spec.effect,positive,TraitGroups[i]);
        }
        auto* close = addChild<Button>("返回",UiRect{956,600,230,50},19,true,Icon::Left);
        close->onClick(resultAction(Slot::Count));
        close->focus();
    }

private:
    const Game& game_;
    const Catalog& content_;
    static UiRect row(int i) { return {95,149+i*127,586,116}; }
    static UiRect traitRow(int i) { return {699,149+i*101,486,92}; }

    void drawTopmostOverlay() override { drawHoverPreview(); }

    void draw() override
    {
        const auto& f = game_.fight();
        const auto& build = f.build;
        const auto& legacy = f.expedition.legacy;
        inspectionSurface(Sheet);
        symbol(Icon::TagEquipment,{94,65,30,30});
        label("隨身行裝",28,138,65,gold);
        label("寄出後立即卸下。結算時入庫，戰敗也能帶回。",16,301,74,ink);
        symbol(Icon::Transfer,{97,113,22,22},positive);
        const bool unlocked = game_.owns(Artifact::Seal);
        const auto status = !unlocked ? artifactHint(game_) :
            game_.offer() ? "完成本次選擇後即可寄回裝備" :
            std::format("可寄回 {} 件   ·   僅限新裝或更高品級",game_.deliveries());
        label(status,17,130,116,unlocked ? positive : context);
        label("本局特質",22,700,109,gold);
        constexpr Table<Slot,Icon> icons{Icon::Sword,Icon::Armor,Icon::Seal};
        for (int i = 0; i < id(Slot::Count); ++i)
        {
            const auto box = row(i);
            const auto slot = Slot(i);
            const auto piece = build.worn(slot);
            panel(box,Back);
            if (!piece)
            {
                symbol(icons[i],{box.x+27,box.y+39,36,36},muted);
                label(SlotNames[i],19,box.x+89,box.y+48,muted);
                label("在藏兵閣或強敵身上尋得",16,box.x+171,box.y+51,muted);
                continue;
            }
            const auto gear = piece.gear;
            const auto suit = suitOf(gear);
            asset("item",content_.item(Equipment[id(gear)].item).iconId,{box.x+16,box.y+22,58,58});
            rankMarks(box.x+25,box.y+86,piece.rank);
            label(gearName(content_,piece),20,box.x+90,box.y+16,gradeTint(piece.rank));
            if (build.pairing() == pairingOf(gear))
                alignRight(std::format("混搭  {}", Pairings[id(build.pairing())].name),16,box.x+446,box.y+18,positive);
            label(gearEffect(piece),17,box.x+90,box.y+46,ink,359);
            const int pieces = build.pieces(suit);
            label(setBonus(suit,pieces),15,box.x+90,box.y+73,pieces >= 2 ? positive : muted,367,2,3);
            if (!game_.canShip(slot))
            {
                const bool owned = piece.rank <= legacy.ranks[id(gear)];
                const bool sent = f.record.finds.shipped[id(gear)] != 0;
                centered(sent ? "已寄回" : owned ? "已入庫" : !unlocked ? "待取令" : game_.offer() ? "待選擇" : "無餘次",
                    16,{box.x+box.w-131,box.y+29,111,48},owned || sent ? positive : muted);
            }
        }
        for (int i = 0; i < int(TraitLevels.size()); ++i)
        {
            const auto box = traitRow(i);
            const auto trait = build.trait(i);
            panel(box,Back);
            if (trait == Trait::Count)
            {
                symbol(Icon::TagTalentEquipment,{box.x+21,box.y+27,36,36},muted);
                label(TraitGroups[i],19,box.x+85,box.y+35,muted);
                label(std::format("{} 級時擇一",TraitLevels[i]),16,box.x+289,box.y+38,muted);
                continue;
            }
            const auto& spec = Traits[id(trait)];
            asset("chess-magic-icons", content_.traitSkill(trait).IconID,{box.x+16,box.y+20,49,49});
            label(spec.name,19,box.x+83,box.y+12,positive);
            label(spec.effect,16,box.x+83,box.y+39,ink,385,2,4);
        }
        const int quest = legacy.tracked;
        if (quest >= 0 && !legacy.stories[quest].complete())
        {
            const auto& story = Quests[quest];
            const auto& task = story.tasks[legacy.stories[quest].step];
            symbol(Icon::Flag,{703,470,20,20},context);
            label(story.name,17,734,472,context);
            label(std::format("{} / {}",game_.progress(Quest(quest)),task.target),17,1088,471,ink);
            label(task.text,16,734,503,ink,443);
        }
        divider(95,546,1090);
        symbol(Icon::Ultimate,{96,567,23,23},exclusive);
        label(std::format("本境隱聞   ·   {}",secretHint(f)),18,130,570,exclusive,955);
        std::string sent;
        for (int i = 0; i < id(Gear::Count); ++i)
            if (const int rank = f.record.finds.shipped[i])
                sent += std::format("   {}",gearName(content_, {Gear(i),rank}));
        label(sent.empty() ? "破卷會額外帶回一件未入庫的最高品級裝備。同品級時兵器優先。" :
            std::format("已寄回{}",sent),16,96,619,sent.empty() ? muted : positive);
    }
};
} // namespace

UiTask<bool> editOutfit(UiFlow& ui, Legacy& collection, const Catalog& content)
{
    Wardrobe wardrobe(collection,content);
    co_return co_await ui.run(wardrobe);
}

UiTask<bool> chooseStory(UiFlow& ui, Legacy& collection, Stage stage, const Catalog& content)
{
    Stories stories(collection,stage,content);
    co_return co_await ui.run(stories);
}

UiTask<> inspectPack(UiFlow& ui, Game& game)
{
    for (;;)
    {
        Pack pack(game);
        const auto slot = co_await ui.run(pack);
        if (slot == Slot::Count) co_return;
        auto background = ui.openWithoutInput(pack);
        const auto piece = game.fight().build.worn(slot);
        ChessConfirmation prompt{.title = "寄回藏兵庫？", .accept = "寄回",
            .description = std::format("立即卸下「{}」，消耗一次寄送機會。本局結算後可由任何俠客穿戴。",gearName(game.fight().catalog,piece))};
        if (co_await confirmChessAction(ui,std::move(prompt))) game.ship(slot);
    }
}
} // namespace KysChess::Swarm
