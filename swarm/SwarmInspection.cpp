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
}

bool PreviewGuard::ready(bool keyboardFocus)
{
    if (openingPointer_ == PointerInput::instance().logicalPointerUiPosition()) return keyboardFocus;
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
    case Section::InnerSkills: return {"內功", Icon::Cultivation, context, build.innerCount(), InnerLimit, "升級時修習內功，與相合的武學一同悟出絕學。"};
    case Section::Relics: return {"珍寶", Icon::Bag, exclusive, build.relicCount(), RelicLimit, "尋訪藏寶匣或擊破精銳，收集本局生效的珍寶。"};
    }
    std::unreachable();
}

std::string unlockHint(Requirement need)
{
    if (need.hero != Hero::Count) return std::format("解鎖{}", Heroes[id(need.hero)].name);
    return std::format("開啟{}", Stages[id(need.stage)].name);
}

void drawArtMetrics(const Build& current, const Build& projected, Art art, UiRect area)
{
    const bool stacked = area.h >= 48;
    const int rank = projected.rank(art), oldRank = current.rank(art);
    const auto metric = [&](bool interval, int value, int previous) {
        const int x = area.x + (interval && !stacked ? 256 : 0);
        const int y = area.y + (interval && stacked ? area.h - 22 : 0);
        const int size = stacked ? 17 : 18;
        const auto formatValue = [interval](int n) {
            return interval ? std::format("{:.2f}", float(n)/TickRate) : std::to_string(n);
        };
        const auto after = formatValue(value) + (interval ? " 秒" : "");
        const bool changed = oldRank && value != previous;
        const auto before = changed ? formatValue(previous) : "";
        const int advance = changed ? displayTextAdvance(before, size) + 32 : 0;
        const int right = stacked ? x+area.w-displayTextAdvance(after,size) : x+98+advance;
        symbol(interval ? Icon::Speed : Icon::HeavyStrike, {x,y,22,22}, interval ? context : gold);
        label(interval ? "間隔" : "威力", size, x+(stacked ? 30 : 36), y+2, stacked ? muted : ink);
        if (changed)
        {
            label(before, size, right-advance, y+2, muted);
            symbol(Icon::Right, {right-23,y+4,14,14}, muted);
        }
        const bool improved = interval ? value < previous : value > previous;
        label(after, size, right, y+2, changed ? (improved ? positive : negative) : ink);
    };
    metric(false, projected.damage(art, rank), oldRank ? current.damage(art, oldRank) : 0);
    metric(true, projected.cooldown(art, rank), oldRank ? current.cooldown(art, oldRank) : 0);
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
        {{AttackFormRing, HeavyStrike, Armor}},
        {{Character, AttackFormRing, Seal}},
        {{AttackFormRanged, Speed, Duel}},
        {{AttackFormFan, HeavyStrike, Refresh}},
        {{Formation, Speed, AttackFormChain}}
    }};
    return icons[id(art)][id(form)-1];
}

std::vector<KitEntry> kitEntries(const Catalog& content, const Build& build, Section section)
{
    std::vector<KitEntry> entries;
    if (section == Section::Arts)
    {
        for (int i = 0; i < id(Art::Count); ++i)
        {
            const auto art = Art(i);
            if (!build.rank(art)) continue;
            const auto& spec = Arts[i];
            const auto& move = content.move(art);
            entries.push_back({{section,i}, skillImage(move), build.evolved(art) ? spec.ultimate : move.Name,
                spec.description, build.rank(art), ArtMax});
        }
    }
    else if (section == Section::InnerSkills)
    {
        for (int i = 0; i < id(InnerSkill::Count); ++i)
            if (const auto rank = build.rank(InnerSkill(i)))
            {
                const auto& move = content.inner(InnerSkill(i));
                entries.push_back({{section,i}, skillImage(move), move.Name, InnerSkills[i].description, rank, InnerMax});
            }
    }
    else
    {
        for (int i = 0; i < id(Relic::Count); ++i)
            if (build.has(Relic(i)))
            {
                const auto& item = content.item(Relics[i].item);
                entries.push_back({{section,i}, itemImage(item), item.name, relicEffect(Relics[i])});
            }
    }
    return entries;
}

namespace
{

struct Note
{
    Icon icon;
    Color tint;
    std::string title;
    std::string state;
    std::string text;
    bool learned{};
    int painting = -1;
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
    struct Decoration { int y; Icon icon; Color tint; std::string state; int painting; };
    std::vector<Decoration> decorations;
    for (auto& line : layout.lines)
    {
        line.indentPixels += indent;
        if (line.sourceRow % 2 || line.sourceOffset) continue;
        const auto& item = items[line.sourceRow/2];
        decorations.push_back({line.y, item.icon, item.tint, item.state, item.painting});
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
            if (tag.painting >= 0) drawImage("chess-magic-icons", tag.painting, {view.x,y-2,32,32});
            else symbol(tag.icon, {view.x, y-2, 24, 24}, tag.tint);
            label(tag.state, 16, view.x + view.w - displayTextAdvance(tag.state, 16) - 2, y+2, tag.tint);
        }
        area.addTerms(drawChessTermLines(lines, view.x, top), "kit");
    });
}

class Recipe final : public InspectionPage
{
public:
    Recipe(const Catalog& content, Art art, int mastery, bool hidden, const Studies& studies, Hero hero = Hero::Count)
    {
        const auto& spec = Arts[id(art)];
        const auto& move = content.move(art);
        const auto& inner = content.inner(spec.pair);
        std::vector<Note> path{
            Note{Icon::Sword, gold, move.Name, std::format("{} 重",mastery), spec.description, false, move.IconID},
            Note{Icon::Cultivation, context, inner.Name, "一重", InnerSkills[id(spec.pair)].description, false, inner.IconID},
            Note{Icon::Ultimate, positive, spec.ultimate, "絕學", masteryEffect(art, Form::None)}
        };
        const auto& harmony = Harmonies[id(art)];
        if (studies.allows(harmony.need))
        {
            const auto& other = content.inner(harmony.inner);
            path.push_back({Icon::Link, exclusive, other.Name, "亦可悟絕學",
                std::format("武學三重另得「{}」· {}", harmony.name, harmony.effect), false, other.IconID});
        }
        else path.push_back({Icon::Lock, muted, "第二門心法", "未解鎖", unlockHint(harmony.need)});
        for (int c = 0; c < id(Combo::Count); ++c)
        {
            const auto& combo = Combos[c];
            if (combo.primary != art && combo.partner != art) continue;
            const Art mate = combo.primary == art ? combo.partner : combo.primary;
            const auto& mateMove = content.move(mate);
            const int needRank = Build::comboRank(Combo(c), hero);
            const auto requirement = needRank > 1
                ? std::format("配 {}（{} {} 重）", mateMove.Name, content.move(combo.primary).Name, needRank)
                : std::format("配 {}", mateMove.Name);
            path.push_back({Icon::Link, exclusive, std::format("武功組合 · {}", combo.name),
                requirement, combo.summary, false, mateMove.IconID});
        }
        notes(*addChild<ChessInspectorBody>(), {198,272,402,274}, path, 24);
        std::vector<Note> branches;
        for (auto form : {Form::First, Form::Second, Form::Hidden})
        {
            const auto& branch = formInfo(art,form);
            if (form == Form::Hidden && !hidden)
                branches.push_back({Icon::Lock, muted, "未傳之式", "祕傳",
                    std::format("前往{}，解開隱聞並尋訪無名祠。", Stages[id(secretFor(art))].name)});
            else branches.push_back({formIcon(art,form), form == Form::Hidden ? exclusive : context, branch.name,
                form == Form::First ? "第一式" : form == Form::Second ? "第二式" : "祕傳", std::format("{}\n絕學 · {}", branch.effect, branch.mastery)});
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
    Kit(const Combat& fight, Selection selection, std::optional<Choice> offer = {}) :
        content_(fight.catalog), fight_(fight), build_(fight.build)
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
            return inspectRecipe(ui, content_, art, build_.masteryRank(), fight_.knowsHiddenForm(art),
                build_.studies(), build_.hero());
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
    const Catalog& content_;
    const Combat& fight_;
    Build build_;
    std::optional<Selection> preview_;
    std::array<Button*,3> tabs_{};
    std::array<UiRegion*, std::max({ArtLimit, InnerLimit, RelicLimit})> slots_{};
    std::array<int,3> last_{};
    Button *training_{}, *links_{}, *recipe_{};
    ChessInspectorBody* body_{};
    std::vector<KitEntry> entries_;
    std::vector<Note> progress_, techniques_;
    Section section_{};
    int index_{};
    const int total_ = std::max(1, std::accumulate(fight_.player.damage.begin(), fight_.player.damage.end(), 0));

    void show(Section section, int key = -1)
    {
        section_ = section;
        for (int i = 0; i < int(tabs_.size()); ++i) tabs_[i]->selected = i == id(section);
        entries_ = kitEntries(content_, build_, section);
        const int height = section == Section::Arts ? 92 : section == Section::InnerSkills ? 74 : 62;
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
            add(std::format("{} {} 重", content_.move(link.art).Name, link.rank));
        if (link.partner != Art::Count && !build_.rank(link.partner)) add(content_.move(link.partner).Name);
        if (link.inner != InnerSkill::Count && !build_.rank(link.inner)) add(content_.inner(link.inner).Name);
        if (link.form != Form::None && build_.form(link.art) != link.form) add(formInfo(link.art,link.form).name);
        if (link.mastery && !build_.evolved(link.art)) add(Arts[id(link.art)].ultimate);
        return needs;
    }

    void addTechniques(Art art)
    {
        for (const auto& link : fight_.techniques())
        {
            const auto inner = InnerSkill(entries_[index_].selection.key);
            const bool related = section_ == Section::Arts ? link.art == art || link.partner == art :
                link.inner == inner || (link.mastery && build_.matches(link.art, inner));
            if (!related) continue;
            if (link.form == Form::Hidden && !fight_.knowsHiddenForm(link.art)) continue;
            const auto form = build_.form(link.art);
            if (link.form != Form::None && form != Form::None && link.form != form) continue;
            const bool active = link.unlocked(build_);
            const bool learned = active && !link.unlocked(fight_.build);
            auto name = link.name;
            const bool showSource = section_ == Section::InnerSkills || art != link.art;
            if (showSource)
                name += "   ·   " + content_.move(link.art).Name;
            auto text = link.description;
            if (!active) text = std::format("尚需{}\n{}", requirement(link), text);
            techniques_.push_back({active ? Icon::Link : Icon::Lock, active ? positive : muted, std::move(name),
                learned ? "新領悟" : active ? "已生效" : "未領悟", std::move(text), learned,
                active && showSource ? content_.move(link.art).IconID : -1});
        }
        std::stable_partition(techniques_.begin(), techniques_.end(), [](const Note& note) { return note.icon == Icon::Link; });
        std::ranges::stable_partition(techniques_, &Note::learned);
    }

    Art currentArt() const
    {
        const auto key = entries_[index_].selection.key;
        return section_ == Section::Arts ? Art(key) : build_.partner(InnerSkill(key));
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
            recipe_->setVisible(art != Art::Count);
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
            else progress_.push_back({Icon::Cultivation, context, "內功心法", std::format("第 {} 重", entry.rank), entry.description});
            for (int j = 0; j < id(Art::Count); ++j)
            {
                const auto match = Art(j);
                if (isArt ? match != art : !build_.matches(match, InnerSkill(key))) continue;
                const auto& spec = Arts[j];
                const auto& harmony = Harmonies[j];
                const bool alternate = build_.studies().allows(harmony.need);
                auto inner = content_.inner(spec.pair).Name;
                if (alternate) inner += " 或 " + content_.inner(harmony.inner).Name;
                const bool evolved = build_.evolved(match);
                const auto recipe = std::format("{} {} 重  ＋  {}", content_.move(match).Name, build_.masteryRank(), inner);
                progress_.push_back({Icon::Ultimate, evolved ? positive : gold, spec.ultimate,
                    evolved ? fight_.build.evolved(match) ? "已領悟" : "新領悟" : "絕學", std::format("{}\n{}", recipe, masteryEffect(match,build_.form(match)))});
                if (alternate && (isArt || harmony.inner == InnerSkill(key)))
                {
                    const bool active = build_.harmonious(match);
                    progress_.push_back({Icon::Link, active ? positive : context, harmony.name,
                        active ? fight_.build.harmonious(match) ? "已生效" : "新領悟" : "合招",
                        std::format("{}三重 ＋ {}\n{}", content_.move(match).Name, content_.inner(harmony.inner).Name, harmony.effect)});
                }
            }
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
            drawImage(entry.image, {box.x+14,y-22,44,44});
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
        drawImage(entry.image, {530,200,64,64});
        label(entry.name, 25, 614, 203, gold);
        if (entry.rank)
        {
            const auto rank = std::format("{} / {} 重", entry.rank, entry.limit);
            label(rank, 18, 1104-displayTextAdvance(rank,18), 207, info.tint);
        }
        if (section_ == Section::Arts)
        {
            label(entry.description, 18, 614, 244, ink, 490, 2, 4);
            drawArtMetrics(fight_.build, build_, Art(entry.selection.key), {531,281,574,22});
        }
        else
        {
            const auto hint = section_ == Section::InnerSkills ? currentArt() == Art::Count ? "修習即生效" :
                std::format("相合武學    {}", content_.move(currentArt()).Name) :
                std::format("隨身珍寶    {} / {}", info.count, info.limit);
            label(hint, 18, 614, 244, info.tint);
        }
    }
};
} // namespace

UiTask<> inspectRecipe(UiFlow ui, const Catalog& content, Art art, int mastery, bool hidden, Studies studies, Hero hero)
{
    Recipe recipe(content, art, mastery, hidden, studies, hero);
    co_await ui.run(recipe);
}

UiTask<> inspectKit(UiFlow ui, const Combat& fight, Selection selection)
{
    Kit kit(fight, selection);
    co_await ui.run(kit);
}

UiTask<> previewChoice(UiFlow ui, const Combat& fight, Choice choice)
{
    assert(canStudy(choice.gift));
    const auto section = choice.gift == Gift::Inner ? Section::InnerSkills :
        choice.gift == Gift::Treasure ? Section::Relics : Section::Arts;
    Kit kit(fight, {section, choice.key}, choice);
    co_await ui.run(kit);
}
} // namespace KysChess::Swarm
