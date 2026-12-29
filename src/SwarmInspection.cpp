#include "SwarmInspection.h"

#include "Button.h"
#include "ChessGlossaryUi.h"
#include "SwarmUi.h"
#include "UiFlow.h"
#include "UiGeometry.h"

#include <algorithm>
#include <format>
#include <numeric>

namespace KysChess::Swarm
{
using namespace ChessUiStyle;

InspectionPage::InspectionPage()
{
    setFocusNavigation(UiFocusDirection::Spatial);
    onBack(resultAction());
    openingPointer_ = PointerInput::instance().logicalPointerUiPosition();
}

bool InspectionPage::previewReady()
{
    // A control under the pointer on the previous page wasn't a request for a tooltip here.
    if (openingPointer_ == PointerInput::instance().logicalPointerUiPosition()) return usesKeyboardFocus();
    openingPointer_.reset();
    return true;
}

void InspectionPage::drawTopmostOverlay()
{
    if (previewReady()) drawHoverPreview();
}

SectionInfo sectionInfo(const Build& build, Section section)
{
    switch (section)
    {
    case Section::Arts: return {"武學", Icon::Sword, gold, build.artCount(), ArtLimit, "拾取玉露升級，或尋訪武學碑，習得新的招式。"};
    case Section::Manuals: return {"內功", Icon::Book, context, build.manualCount(), ManualLimit, "升級時修習內功，與相合的武學一同悟出絕學。"};
    case Section::Relics: return {"珍寶", Icon::Bag, exclusive, build.relicCount(), RelicLimit, "尋訪藏寶匣或擊破精銳，收集本局生效的珍寶。"};
    }
    std::unreachable();
}

Art pairedArt(Manual manual)
{
    return Art(std::ranges::find(Arts, manual, &ArtInfo::pair) - Arts.begin());
}

bool canStudy(Gift gift)
{
    return gift == Gift::Technique || gift == Gift::Inner || gift == Gift::Form || gift == Gift::Treasure;
}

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

namespace
{
struct Entry
{
    Selection selection;
    int item;
    std::string name;
    std::string description;
    int rank{};
    int limit{};
};

struct Note
{
    Icon icon;
    Color tint;
    std::string title;
    std::string state;
    std::string text;
    bool learned{};
    int item = -1;
};

// The shared chess body lays out the description, links and scroll thumb together.
// Reserve the same left margin for the icon on every wrapped line.
void notes(ChessInspectorBody& body, UiRect frame, std::span<const Note> items, int gap = 18)
{
    std::vector<PanelTextSourceRow> rows;
    for (const auto& item : items)
    {
        rows.push_back({.text = item.title, .fontSizeDelta = 1, .spacingBefore = rows.empty() ? 3 : gap,
            .spacingAfter = 8, .tone = PanelTextTone::Heading});
        rows.push_back({.text = item.text, .spacingAfter = 6, .terms = chessEffectTerms(item.text), .highlightValues = true});
    }
    constexpr int indent = 42;
    auto layout = ChessInspectorBody::measureText({frame.w-indent, frame.h}, rows, Type::body);
    struct Decoration { int y; Icon icon; Color tint; std::string state; int item; };
    std::vector<Decoration> decorations;
    for (auto& line : layout.lines)
    {
        line.indentPixels += indent;
        if (line.sourceRow % 2 || line.sourceOffset) continue;
        const auto& item = items[line.sourceRow/2];
        decorations.push_back({line.y, item.icon, item.tint, item.state, item.item});
    }
    const int height = layout.scrollHeight();
    body.scrollBy({0, -body.offset().y});
    body.setContent(frame, height, [lines = std::move(layout.lines), icons = std::move(decorations)](ChessTextArea& area) {
        const auto clip = area.clipContent();
        const auto view = area.viewport();
        const int top = view.y - int(area.offset().y);
        for (const auto& tag : icons)
        {
            const int y = top + tag.y;
            if (tag.item >= 0) asset("item", tag.item, {view.x,y-2,32,32});
            else symbol(tag.icon, {view.x, y-2, 24, 24}, tag.tint);
            label(tag.state, 16, view.x + view.w - displayTextAdvance(tag.state, 16) - 2, y+2, tag.tint);
        }
        area.addTerms(drawChessTermLines(lines, view.x, top), "kit");
    });
}

class Recipe final : public InspectionPage
{
public:
    Recipe(const ChessGameContent& content, Art art, int mastery, bool hidden)
    {
        const auto& spec = Arts[id(art)];
        const auto& pair = Manuals[id(spec.pair)];
        const std::array path{
            Note{Icon::Sword, gold, artName(content,art), std::format("{} 重",mastery), spec.description, false, spec.icon},
            Note{Icon::Book, context, itemName(content,pair.item), "一重", pair.description, false, pair.item},
            Note{Icon::Ultimate, positive, spec.ultimate, "絕學", spec.bonus}
        };
        notes(*addChild<ChessInspectorBody>(), {198,272,402,274}, path, 42);
        std::vector<Note> branches;
        for (auto form : {Form::First, Form::Second, Form::Hidden})
        {
            const auto& branch = formInfo(art,form);
            if (form == Form::Hidden && !hidden)
                branches.push_back({Icon::Lock, muted, "未傳之式", "祕傳",
                    std::format("前往{}，解開隱聞並尋訪無名祠。", Stages[id(secretFor(art))].name)});
            else branches.push_back({formIcon(art,form), form == Form::Hidden ? exclusive : context, branch.name,
                form == Form::First ? "第一式" : form == Form::Second ? "第二式" : "祕傳", branch.effect});
        }
        notes(*addChild<ChessInspectorBody>(), {682,272,402,274}, branches, 42);
        auto* back = addChild<Button>("返回", UiRect{970,146,138,46}, 18, false, Icon::Left);
        back->onClick(backAction());
        back->focus();
    }

private:
    void draw() override
    {
        inspectionSurface({148,120,984,480});
        symbol(Icon::Catalog, {174,155,28,28});
        label("絕學圖譜", 24, 214, 157, gold);
        panel({172,210,454,362}, panelFill);
        panel({656,210,452,362}, panelFill);
        label("武學與內功", 19, 198, 227, gold);
        label("三重分支", 19, 682, 227, gold);
        label("本局擇一", 16, 1018, 229, muted);
    }
};

class Kit final : public InspectionPage
{
public:
    Kit(const ChessGameContent& content, const Combat& fight, Selection selection, std::optional<Choice> offer = {}) :
        content_(content), fight_(fight), build_(fight.build)
    {
        if (offer)
        {
            build_.take(*offer);
            preview_ = selection;
        }
        for (int i = 0; i < int(tabs_.size()); ++i)
        {
            const auto info = sectionInfo(build_, Section(i));
            const auto box = UiGeometry::gridCell({346,103,570,48}, i, 3, 1, {8,0});
            auto* tab = addChild<Button>(std::format("{}   {} / {}", info.name, info.count, info.limit), box, 18, false, info.icon);
            tab->onClick([this,i] { show(Section(i)); });
            tabs_[i] = tab;
        }
        addChild<Button>("返回", UiRect{990,103,140,48}, 18, false, Icon::Left)->onClick(backAction());
        for (int i = 0; i < int(slots_.size()); ++i)
        {
            slots_[i] = addChild<UiRegion>();
            slots_[i]->onClick([this,i] { select(i); });
        }
        recipe_ = addChild<Button>("圖譜", UiRect{892,193,108,42}, 17, false, Icon::Catalog);
        recipe_->onClick([this](UiFlow ui) {
            const auto art = currentArt();
            return inspectRecipe(ui, content_, art, build_.masteryRank(), fight_.knowsHiddenForm(art));
        });
        training_ = addChild<Button>("修習", UiRect{528,323,266,46}, 18, false, Icon::Cultivation);
        links_ = addChild<Button>("戰訣", UiRect{806,323,302,46}, 18, false, Icon::Link);
        training_->onClick([this] { details(false); });
        links_->onClick([this] { details(true); });
        body_ = addChild<ChessInspectorBody>();
        show(selection.section, selection.key);
        if (entries_.empty()) tabs_[id(selection.section)]->focus();
        else slots_[index_]->focus();
    }

private:
    const ChessGameContent& content_;
    const Combat& fight_;
    Build build_;
    std::optional<Selection> preview_;
    std::array<Button*,3> tabs_{};
    std::array<UiRegion*, std::max({ArtLimit, ManualLimit, RelicLimit})> slots_{};
    std::array<int,3> last_{};
    Button *training_{}, *links_{}, *recipe_{};
    ChessInspectorBody* body_{};
    std::vector<Entry> entries_;
    std::vector<Note> progress_, techniques_;
    Section section_{};
    int index_{};
    const int total_ = std::max(1, std::accumulate(fight_.player.damage.begin(), fight_.player.damage.end(), 0));

    void show(Section section, int key = -1)
    {
        section_ = section;
        for (int i = 0; i < int(tabs_.size()); ++i) tabs_[i]->selected = i == id(section);
        entries_.clear();
        if (section == Section::Arts)
        {
            for (int i = 0; i < id(Art::Count); ++i)
            {
                const auto art = Art(i);
                if (!build_.rank(art)) continue;
                const auto& spec = Arts[i];
                entries_.push_back({{section,i}, spec.icon, build_.evolved(art) ? spec.ultimate : artName(content_,art),
                    spec.description, build_.rank(art), ArtMax});
            }
        }
        else if (section == Section::Manuals)
        {
            for (int i = 0; i < id(Manual::Count); ++i)
                if (const auto rank = build_.rank(Manual(i)))
                    entries_.push_back({{section,i}, Manuals[i].item, itemName(content_,Manuals[i].item),
                        Manuals[i].description, rank, ManualMax});
        }
        else
        {
            for (int i = 0; i < id(Relic::Count); ++i)
                if (build_.has(Relic(i)))
                    entries_.push_back({{section,i}, Relics[i].item, itemName(content_,Relics[i].item), Relics[i].description});
        }
        const int height = section == Section::Arts ? 92 : section == Section::Manuals ? 74 : 62;
        for (int i = 0; i < int(slots_.size()); ++i)
        {
            const bool visible = i < int(entries_.size());
            slots_[i]->setVisible(visible);
            slots_[i]->setFrame({150,177+i*(height+10),330,height});
            if (visible && entries_[i].selection.key == key) last_[id(section)] = i;
        }
        recipe_->setVisible(!entries_.empty() && section != Section::Relics);
        training_->setVisible(false);
        links_->setVisible(false);
        body_->setVisible(false);
        if (!entries_.empty()) select(last_[id(section)]);
    }

    std::string requirement(const TechniqueLink& link) const
    {
        std::string needs;
        const auto add = [&](const std::string& text) {
            if (!needs.empty()) needs += "、";
            needs += text;
        };
        if (build_.rank(link.art) < link.rank)
            add(std::format("{} {} 重", artName(content_, link.art), link.rank));
        if (link.partner != Art::Count && !build_.rank(link.partner)) add(artName(content_, link.partner));
        if (link.manual != Manual::Count && !build_.rank(link.manual)) add(itemName(content_, Manuals[id(link.manual)].item));
        if (link.form != Form::None && build_.form(link.art) != link.form) add(formInfo(link.art,link.form).name);
        if (link.mastery && !build_.evolved(link.art)) add(Arts[id(link.art)].ultimate);
        return needs;
    }

    void addTechniques(Art art)
    {
        for (const auto& link : fight_.techniques())
        {
            const bool related = section_ == Section::Arts ? link.art == art || link.partner == art :
                link.manual == Arts[id(art)].pair || (link.art == art && link.mastery);
            if (!related) continue;
            if (link.form == Form::Hidden && !fight_.knowsHiddenForm(link.art)) continue;
            const auto form = build_.form(link.art);
            if (link.form != Form::None && form != Form::None && link.form != form) continue;
            const bool active = link.unlocked(build_);
            const bool learned = active && !link.unlocked(fight_.build);
            auto name = link.name;
            const bool showSource = section_ == Section::Manuals || art != link.art;
            if (showSource)
                name += "   ·   " + artName(content_,link.art);
            auto text = link.description;
            if (!active) text = std::format("尚需{}\n{}", requirement(link), text);
            techniques_.push_back({active ? Icon::Link : Icon::Lock, active ? positive : muted, std::move(name),
                learned ? "新領悟" : active ? "已生效" : "未領悟", std::move(text), learned,
                active && showSource ? Arts[id(link.art)].icon : -1});
        }
        std::stable_partition(techniques_.begin(), techniques_.end(), [](const Note& note) { return note.icon == Icon::Link; });
        std::ranges::stable_partition(techniques_, &Note::learned);
    }

    Art currentArt() const
    {
        const auto key = entries_[index_].selection.key;
        return section_ == Section::Arts ? Art(key) : pairedArt(Manual(key));
    }

    void select(int i)
    {
        last_[id(section_)] = index_ = i;
        const auto& entry = entries_[i];
        const int key = entry.selection.key;
        progress_.clear();
        techniques_.clear();
        if (section_ == Section::Relics)
        {
            const auto relic = Relic(key);
            const bool spent = relic == Relic::Snow && fight_.player.revived;
            progress_.push_back({Icon::Bag, spent ? muted : exclusive, "珍寶效果", spent ? "已用於護命" : "本局生效", entry.description});
            for (const auto& deed : Deeds)
                if (deed.treasure == relic) progress_.push_back({Icon::Victory, gold, deed.name, "隱聞", deed.hint});
        }
        else
        {
            const bool isArt = section_ == Section::Arts;
            const auto art = currentArt();
            const auto& spec = Arts[id(art)];
            if (isArt)
            {
                const auto form = build_.form(art);
                if (form != Form::None)
                {
                    const auto& branch = formInfo(art, form);
                    progress_.push_back({formIcon(art,form), form == Form::Hidden ? exclusive : context,
                        branch.name, form == Form::Hidden ? "祕傳" : "已選招式", branch.effect});
                }
                else
                {
                    const bool hidden = fight_.knowsHiddenForm(art);
                    const auto& forms = Forms[id(art)];
                    auto choices = std::format("{}、{}", forms[0].name, forms[1].name);
                    if (hidden) choices += std::format("、{}", forms[2].name);
                    progress_.push_back({Icon::AttackFormFan, context, "招式分支", entry.rank < FormRank ? "三重開啟" : "可選招式",
                        std::format("從{}中選一式。", choices)});
                }
            }
            else progress_.push_back({Icon::Book, context, "內功心法", std::format("第 {} 重", entry.rank), entry.description});
            const auto& manual = itemName(content_, Manuals[id(spec.pair)].item);
            const bool evolved = build_.evolved(art);
            const auto recipe = std::format("{} {} 重  ＋  {}", artName(content_,art), build_.masteryRank(), manual);
            progress_.push_back({Icon::Ultimate, evolved ? positive : gold, spec.ultimate,
                evolved ? fight_.build.evolved(art) ? "已領悟" : "新領悟" : "絕學", std::format("{}\n{}", recipe, spec.bonus)});
            addTechniques(art);
        }
        const bool hasLinks = !techniques_.empty();
        training_->setVisible(hasLinks);
        links_->setVisible(hasLinks);
        links_->text = std::format("戰訣    {}", techniques_.size());
        details(preview_ == entry.selection && hasLinks && techniques_.front().learned);
    }

    void details(bool showLinks)
    {
        training_->selected = !showLinks;
        links_->selected = showLinks;
        const int top = links_->getVisible() ? 398 : section_ == Section::Arts ? 340 : 302;
        notes(*body_, {530,top,574,590-top}, showLinks ? techniques_ : progress_);
    }

    bool onNavigate(UiNavigation nav) override
    {
        return nav.isScrollKey() && body_->getVisible() && body_->routeScrollKey(nav);
    }

    void artMetrics(Art art) const
    {
        const auto& current = fight_.build;
        const auto rank = build_.rank(art);
        const auto oldRank = current.rank(art);
        const bool compare = preview_ && oldRank;
        const auto metric = [](int x, const char* title, int value, int previous, bool interval) {
            const auto formatValue = [interval](int n) {
                return interval ? std::format("{:.2f}", float(n)/TickRate) : std::to_string(n);
            };
            label(title, 18, x, 283, ink);
            x += 62;
            Color color = ink;
            if (value != previous)
            {
                const auto from = formatValue(previous);
                label(from, 18, x, 283, muted);
                x += displayTextAdvance(from, 18) + 9;
                symbol(Icon::Right, {x,285,14,14}, muted);
                x += 23;
                const bool improved = interval ? value < previous : value > previous;
                color = improved ? positive : negative;
            }
            label(formatValue(value) + (interval ? " 秒" : ""), 18, x, 283, color);
        };
        const int damage = build_.damage(art, rank);
        const int cooldown = build_.cooldown(art, rank);
        symbol(Icon::HeavyStrike, {531,281,22,22}, gold);
        metric(567, "威力", damage, compare ? current.damage(art, oldRank) : damage, false);
        symbol(Icon::Speed, {787,281,22,22}, context);
        metric(823, "間隔", cooldown, compare ? current.cooldown(art, oldRank) : cooldown, true);
    }

    void draw() override
    {
        inspectionSurface({124,78,1032,564});
        symbol(preview_ ? Icon::Eye : Icon::Book, {152,113,28,28});
        label(preview_ ? "選取預覽" : "武學與珍寶", 24, 192, 115, gold);
        const auto info = sectionInfo(build_, section_);
        if (entries_.empty())
        {
            symbol(info.icon, {610,297,60,60}, info.tint);
            centered(std::format("尚未取得{}", info.name), 22, {150,378,980,32}, ink);
            centered(info.hint, 18, {150,426,980,30}, muted);
            return;
        }
        for (int i = 0; i < int(entries_.size()); ++i)
        {
            const auto& entry = entries_[i];
            const auto box = slots_[i]->bounds();
            auto state = slots_[i]->interaction();
            state.selected = index_ == i;
            controlSurface(box, state);
            const int y = int(box.center().y);
            asset("item", entry.item, {box.x+14,y-22,44,44});
            const bool art = section_ == Section::Arts;
            const auto tag = preview_ == entry.selection ? "預覽" : entry.rank ? std::format("{} 重",entry.rank) : "";
            label(entry.name, 18, box.x+72, y-(art ? 23 : 9), ink, 180);
            label(tag, 16, box.x+box.w-16-displayTextAdvance(tag,16), y-(art ? 22 : 8), info.tint);
            if (art)
            {
                const float share = float(fight_.player.damage[entry.selection.key]) / total_;
                meter({box.x+72, y+14, 135, 5}, share, context);
                const auto value = std::format("傷害 {:.0f}%", 100*share);
                label(value, 16, box.x+box.w-16-displayTextAdvance(value,16), y+8, muted);
            }
        }
        panel({504,177,626,439}, panelFill);
        const auto& entry = entries_[index_];
        asset("item", entry.item, {530,200,64,64});
        label(entry.name, 25, 614, 203, gold);
        if (entry.rank)
        {
            const auto rank = std::format("{} / {} 重", entry.rank, entry.limit);
            label(rank, 18, 1104-displayTextAdvance(rank,18), 207, info.tint);
        }
        if (section_ == Section::Arts)
        {
            label(entry.description, 18, 614, 244, ink, 490, 2, 4);
            artMetrics(Art(entry.selection.key));
        }
        else
        {
            const auto hint = section_ == Section::Manuals ? std::format("相合武學    {}", artName(content_,currentArt())) :
                std::format("隨身珍寶    {} / {}", info.count, info.limit);
            label(hint, 18, 614, 244, info.tint);
        }
    }
};
} // namespace

UiTask<> inspectRecipe(UiFlow ui, const ChessGameContent& content, Art art, int mastery, bool hidden)
{
    Recipe recipe(content, art, mastery, hidden);
    co_await ui.run(recipe);
}

UiTask<> inspectKit(UiFlow ui, const ChessGameContent& content, const Combat& fight, Selection selection)
{
    Kit kit(content, fight, selection);
    co_await ui.run(kit);
}

UiTask<> previewChoice(UiFlow ui, const ChessGameContent& content, const Combat& fight, Choice choice)
{
    assert(canStudy(choice.gift));
    const auto section = choice.gift == Gift::Inner ? Section::Manuals :
        choice.gift == Gift::Treasure ? Section::Relics : Section::Arts;
    Kit kit(content, fight, {section, choice.key}, choice);
    co_await ui.run(kit);
}
} // namespace KysChess::Swarm
