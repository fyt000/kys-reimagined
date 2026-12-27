#ifndef __EMSCRIPTEN__
#include "FighterEditor.h"

#include "BattleSceneHades.h"
#include "BattleSceneRenderMath.h"
#include "Button.h"
#include "ChessApplicationSessionHost.h"
#include "ChessBattleOverview.h"
#include "ChessCatalogQueries.h"
#include "ChessRoleDefinition.h"
#include "ChessStandaloneBattle.h"
#include "ChessUiCommon.h"
#include "FighterDocument.h"
#include "UiGeometry.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <numbers>
#include <numeric>

namespace KysChess
{
namespace
{
namespace Ui = ChessUiStyle;
using Icon = Ui::Icon;
using Mode = BattleSceneHades::Framing;
constexpr UiRect Stage{0, 60, 924, 440};
constexpr int StripCount = 10;
constexpr int LogRows = 8;
constexpr int Inspector = 942;
constexpr UiRect LogArea{Inspector, 164, 320, 448};
constexpr Color Near{255, 205, 103, 255}, Far{255, 143, 109, 255}, Root{221, 181, 255, 255};
constexpr Color Pick{108, 229, 236, 255}, Crop{188, 222, 149, 255};
constexpr std::array Colors{Near, Far, Root, Pick, Crop};
constexpr std::array Names{"近腳", "遠腳", "站位", "選取框", "投影範圍"};
constexpr std::array Facings{Towards_LeftUp, Towards_RightUp, Towards_LeftDown, Towards_RightDown};
constexpr std::array FacingNames{"右上", "右下", "左上", "左下"};
enum Tool { NearFoot, FarFoot, Position, Selection, CropBox, Resize, Pan };
enum Compare { Edit, Saved, Original };

std::filesystem::path sheetPath(const std::filesystem::path& folder, int fighterId)
{
    return folder / std::format("fight{:03}.json", fighterId);
}

UiPoint constrainSole(UiPoint p, UiRect r)
{
    // The outsole can touch the bottom edge of the last opaque texel.
    return {std::clamp(p.x, float(r.x), float(r.x + r.w)), std::clamp(p.y, float(r.y), float(r.y + r.h))};
}

struct EditLabel
{
    std::string title, value;
    Color color = Ui::ink;
};

EditLabel describeEdit(const FighterEdit& edit)
{
    if (edit.isScale())
        return {"整套比例", std::format("{:.1f}% → {:.1f}%", edit.oldScale * 100, edit.newScale * 100), Root};
    const auto& a = edit.before;
    const auto& b = edit.after;
    const auto movement = [](Tool t, UiPoint from, UiPoint to) -> EditLabel {
        return {Names[t], std::format("({}, {}) → ({}, {})", from.x, from.y, to.x, to.y), Colors[t]};
    };
    const int fields = (a.root != b.root) + (a.pick != b.pick) + (a.feet != b.feet) + (a.shadow != b.shadow);
    if (fields > 1) return {"還原本格", "套用已儲存的標記"};
    if (a.root != b.root) return movement(Position, a.root, b.root);
    if (a.pick != b.pick) return movement(Selection, a.pick, b.pick);
    if (a.feet.size() != b.feet.size())
    {
        constexpr std::array names{"騰空", "單腳", "雙腳"};
        return {"接地方式", std::format("{} → {}", names[a.feet.size()], names[b.feet.size()]), Near};
    }
    if (a.shadow != b.shadow)
    {
        const auto rect = [](UiRect r) {
            return r.w ? std::format("{},{}  {}×{}", r.x, r.y, r.w, r.h) : std::string("自動");
        };
        return {Names[CropBox], std::format("{} → {}", rect(a.shadow), rect(b.shadow)), Crop};
    }
    // The near and far labels swap when a sole crosses the other's depth.
    for (int i = 0; i < int(a.feet.size()); ++i)
        if (!std::ranges::contains(b.feet, a.feet[i]))
        {
            if (a.feet.size() == 1) return movement(NearFoot, a.feet[i], b.feet[i]);
            const auto fixed = a.feet[1 - i];
            if (!std::ranges::contains(b.feet, fixed)) return {"還原雙腳", "套用已儲存的兩個落點", Near};
            return movement(Tool(i), a.feet[i], b.feet[fixed == b.feet[0] ? 1 : 0]);
        }
    return {"調換雙腳", "交換近腳與遠腳的落點", Near};
}

class FighterPicker : public UiScreen<int>
{
public:
    FighterPicker(const std::vector<int>& fighterIds, int selected, const ChessGameContent& content,
        const std::map<int, int>& aliases)
        : UiScreen(UiLayer::Dialog), fighterIds_(fighterIds), selected_(selected)
    {
        // Keep the displayed name and portrait from the same owner of the bank.
        for (const auto& [id, role] : content.roles())
        {
            auto& owner = owners_[role.FighterID];
            if (!owner || owner->Name == "無用") owner = &role;
        }
        for (int fighterId : fighterIds) labels_[fighterId] = std::format("{:03}", fighterId);
        for (const auto& [alias, fighterId] : aliases) labels_[fighterId] += std::format(" / {:03}", alias);
        const int index = int(std::ranges::find(fighterIds, selected) - fighterIds.begin());
        page_ = index / PageSize;
        const int rows = (std::min(int(fighterIds.size()), PageSize) + 3) / 4;
        const int height = 102 + rows * 98;
        frame_ = {176, (720 - height) / 2, 928, height};
        setFocusNavigation(UiFocusDirection::Spatial);
        onBack(resultAction(selected));
        addChild<Button>("", UiRect{frame_.x + frame_.w - 56, frame_.y + 12, 44, 44}, 18, false, Icon::Close)
            ->onClick(backAction());
        for (int i = 0; i < std::min(int(fighterIds.size()), PageSize); ++i)
        {
            const auto cell = UiGeometry::gridCell({200, frame_.y + 86, 880, rows * 98 - 10}, i, 4, rows, {12, 10});
            auto* card = cards_[i] = addChild<UiRegion>(cell);
            card->onClick([this, i] { complete(fighterIds_[page_ * PageSize + i]); });
            if (i == index % PageSize) card->focus();
        }
        if (int(fighterIds.size()) > PageSize)
        {
            const int pages = (int(fighterIds.size()) + PageSize - 1) / PageSize;
            for (int step : {-1, 1})
                addChild<Button>("", UiRect{878 + step * 86, frame_.y + 14, 48, 42}, 18, false, step < 0 ? Icon::Left : Icon::Right)
                    ->onClick([this, step, pages] { page_ = (page_ + pages + step) % pages; });
        }
    }

private:
    UiRect frame_;
    static constexpr int PageSize = 12;
    const std::vector<int>& fighterIds_;
    int selected_, page_{};
    std::map<int, const ChessRoleDefinition*> owners_;
    std::map<int, std::string> labels_;
    std::array<UiRegion*, PageSize> cards_{};
    void layout() override
    {
        for (int i = 0; i < std::min(int(fighterIds_.size()), PageSize); ++i)
            cards_[i]->setVisible(page_ * PageSize + i < int(fighterIds_.size()));
    }
    void draw() override
    {
        Ui::modalShell(frame_, "選擇武者", true);
        if (int(fighterIds_.size()) > PageSize)
            Ui::controlLabel({842, frame_.y + 14, 120, 42},
                std::format("{} / {}", page_ + 1, (fighterIds_.size() + PageSize - 1) / PageSize), 18, Ui::gold);
        for (int i = 0; i < PageSize && page_ * PageSize + i < int(fighterIds_.size()); ++i)
        {
            const auto r = cards_[i]->bounds();
            auto state = cards_[i]->interaction();
            int fighterId = fighterIds_[page_ * PageSize + i];
            state.selected = fighterId == selected_;
            Ui::controlSurface(r, state);
            const auto owner = owners_.find(fighterId);
            if (owner != owners_.end()) Ui::asset("head", owner->second->HeadID, {r.x + 8, r.y + 8, 72, 72});
            Ui::label(labels_.at(fighterId), 16, r.x + 94, r.y + 15, Ui::gold);
            Ui::label(owner != owners_.end() ? owner->second->Name : "未指派角色", 18, r.x + 94, r.y + 45, Ui::ink, r.w - 98);
        }
    }
};

struct Viewport
{
    UiPoint center{640, 360};
    float zoom = 1;
    UiPoint anchor = Stage.center();
    UiPoint toUi(UiPoint p) const
    {
        auto d = p - center;
        return anchor + UiPoint{d.x * zoom, d.y * zoom};
    }
    UiPoint fromUi(UiPoint p) const
    {
        auto d = p - anchor;
        return center + UiPoint{d.x / zoom, d.y / zoom};
    }
};

struct Handle
{
    Tool tool;
    UiPoint point;
    int corner{};
};

struct Gesture
{
    Handle handle;
    UiPoint start;
    Viewport view;
    FighterMarks initial;
    bool detail{};
    float scale{};
};

class FighterEditor final : public UiScreen<>
{
public:
    FighterEditor(BattleSceneHades& scene, const ChessGameContent& content, int fighterId, std::filesystem::path folder);
    ~FighterEditor() override { release(); }
    UiTask<> tick(UiFlow ui);

private:
    BattleSceneHades& scene_;
    const ChessGameContent& content_;
    std::filesystem::path folder_;
    std::vector<int> fighterIds_;
    std::map<int, int> aliases_;
    int fighterId_{}, facing_ = Towards_RightUp, style_{}, frame_{}, index_{};
    BattleFightLayout layout_{};
    std::optional<FighterDocument> doc_;
    std::map<int, FighterDocument> historyByFighter_;
    TextureGroup* group_{};
    std::vector<FighterPose> staged_;
    FighterMarks live_;
    BattleFighterView plane_;
    TextureWarpper canvas_;
    Viewport view_, closeup_;
    UiRect detailFrame_{18, 310, 248, 172};
    std::optional<Gesture> drag_;
    std::vector<Handle> handles_;
    Tool tool_ = FarFoot;
    Compare compare_ = Edit;
    int angle_ = 45;
    bool paper_ = true, fit_ = true, guides_ = true, detail_ = true, wholeRange_{}, playing_{};
    bool manual_{}, checkFrame_{};
    bool showLog_{};
    int logStart_{};
    bool testHit_{}, rawHit_{};
    int hitFrom_ = 4;
    int shotStep_{};
    bool replaying_{};
    float distance_{};
    std::string notice_;
    Uint64 noticeUntil_{};

    Button *fighterButton_{}, *play_{}, *save_{}, *undo_{}, *redo_{}, *reset_{}, *resetScale_{}, *autoCrop_{};
    Button *guidesButton_{}, *shadowButton_{}, *detailButton_{}, *paperButton_{}, *classicButton_{};
    Button *logButton_{}, *older_{}, *newer_{};
    Button *testHitButton_{}, *rawHitButton_{};
    std::array<Button*, 2> hitTurns_{};
    Button *shotPlay_{}, *shotBack_{}, *shotNext_{}, *shotContact_{};
    std::array<UiRegion*, LogRows> logRows_{};
    std::array<Button*, 2> turns_{}, scope_{}, size_{};
    std::array<Button*, 3> contact_{}, comparison_{};
    std::array<Button*, 4> directions_{}, nudge_{};
    std::array<Button*, 5> styles_{};
    std::array<UiRegion*, 5> tools_{};
    std::array<UiRegion*, StripCount> strip_{};

    void controls();
    void layout() override;
    void draw() override;
    bool onNavigate(UiNavigation nav) override;
    PointerResult onPointerEvent(const PointerEvent& event) override;
    void drawStage();
    void drawInspector();
    void drawLog();
    void drawStrip();
    void drawGuides();
    void drawDetail();
    void drawHandle(Handle h);
    Handle hitAt(UiPoint p) const;
    void message(std::string text);
    void release();
    void load(int fighterId);
    void pose();
    void reframe();
    void update();
    void step(int delta);
    void showShot(int step);
    void seek(int index);
    void comparison(Compare mode);
    void use(Tool tool);
    void contact(int count);
    bool canGround(const FighterMarks& marks, float scale);
    bool canResize(float scale);
    void moveMark(Handle handle, const FighterMarks& before, UiPoint delta);
    void commit();
    void nudge(int dx, int dy);
    void history(bool redo);
    void scrollLog(int rows);
    void revealStep();
    void save();
    void zoom(float multiplier, UiPoint pivot);
    void fit();
    UiTask<> switchPack(UiFlow ui, int delta);
    UiTask<> exit(UiFlow ui);
    UiTask<> help(UiFlow ui);
    bool editable() const { return compare_ == Edit && !playing_; }
    float scale() const
    {
        if (drag_) return drag_->scale;
        return compare_ == Original ? 1.f : compare_ == Saved ? doc_->savedScale() : doc_->scale();
    }
    int stripStart() const { return std::clamp(frame_ - 4, 0, std::max(0, layout_.counts[style_] - StripCount)); }
    int picture(int frame) const;
    TextureWarpper* texture(int i) const { return BattleSceneRenderCommon::fightGroupTexture(group_, i); }
    UiPoint local(UiPoint value) const;
    UiPoint screen(UiPoint source) const { return view_.toUi(plane_.project(local(source))); }
    UiRect bounds() const;
    UiRect crop() const { return live_.shadow.w ? live_.shadow : bounds(); }
};

FighterEditor::FighterEditor(BattleSceneHades& scene, const ChessGameContent& content, int fighterId, std::filesystem::path folder)
    : scene_(scene), content_(content), folder_(std::move(folder))
{
    if (!std::filesystem::is_directory(folder_)) throw std::runtime_error("請從開發版工作目錄啟動校準工具");
    for (const auto& entry : std::filesystem::directory_iterator(folder_))
    {
        const auto name = entry.path().filename().string();
        if (name.size() == 13 && name.starts_with("fight") && name.ends_with(".json")
            && name.find_first_not_of("0123456789", 5) == 8)
            fighterIds_.push_back(std::stoi(name.substr(5, 3)));
    }
    std::ranges::sort(fighterIds_);
    aliases_ = readFighterAliases(folder_ / "catalog.json");
    if (const auto alias = aliases_.find(fighterId); alias != aliases_.end()) fighterId = alias->second;
    if (!std::ranges::contains(fighterIds_, fighterId))
        throw std::runtime_error(std::format("找不到武者 {:03} 的校準檔", fighterId));
    controls();
    load(fighterId);
}

void FighterEditor::release()
{
    if (group_) group_->info_.fighterPoses = std::move(staged_);
}

void FighterEditor::load(int fighterId)
{
    auto* group = TextureManager::getInstance()->getTextureGroup(std::format("fight/fight{:03}", fighterId));
    const auto layout = BattleSceneRenderCommon::readBattleFightLayout(group);
    const auto& counts = layout.counts;
    if (!group->getTextureCount() || std::accumulate(counts.begin(), counts.end(), 0) * 4 != group->getTextureCount())
        throw std::runtime_error("動作與影格數量不同，請更新遊戲素材");
    FighterDocument document(sheetPath(folder_, fighterId), group->getTextureCount(), group->info_.fighterPairs);
    if (auto previous = historyByFighter_.extract(fighterId); previous && previous.mapped().matchesSource(document))
        document = std::move(previous.mapped());
    if (doc_ && !doc_->dirty() && !doc_->edits().empty())
        historyByFighter_.emplace(fighterId_, std::move(*doc_));
    release();
    doc_ = std::move(document);
    logStart_ = 0;
    revealStep();
    group_ = group;
    staged_ = std::move(group_->info_.fighterPoses);
    layout_ = layout;
    fighterId_ = fighterId;
    style_ = layout_.resolve(-1);
    frame_ = 0;
    compare_ = Edit;
    playing_ = false;
    wholeRange_ = false;
    replaying_ = false;
    shotStep_ = 0;
    noticeUntil_ = 0;
    tool_ = FarFoot;
    fit_ = true;
    pose();
}

int FighterEditor::picture(int frame) const
{
    return BattleSceneRenderMath::calRenderUnitPic(layout_, Battle::realTowardsFromFaceTowards(facing_), style_, frame);
}

void FighterEditor::pose()
{
    index_ = picture(frame_);
    live_ = compare_ == Original ? FighterMarks{} : compare_ == Saved ? doc_->savedMarks(index_) : doc_->marks(index_);
    if (compare_ == Edit && tool_ <= FarFoot && int(live_.feet.size()) <= tool_)
        tool_ = live_.feet.empty() ? Position : NearFoot;
    update();
    reframe();
}

void FighterEditor::reframe()
{
    Mode mode{Mode::Hud::None, Pointf{2196, 2124}};
    if (paper_)
    {
        // Magnifying the final canvas cannot recover pixels clipped by the
        // original camera. Reserve room at the same pitch for the whole move,
        // including painted leaps, trails, shadow tips and the fixed click box.
        float distance = 370;
        for (int i = 0; i < layout_.counts[style_]; ++i)
        {
            const int index = picture(i);
            auto* t = texture(index);
            t->load();
            const auto& m = compare_ == Original ? live_ : compare_ == Saved ? doc_->savedMarks(index) : doc_->marks(index);
            const float top = (t->dy + m.root.y) * scale();
            const float left = (t->dx + m.root.x) * scale();
            const float vertical = std::max({top, t->h * scale() - top, 112 - m.pick.y, m.pick.y + 8});
            const float horizontal = std::max({left, t->w * scale() - left, std::abs(m.pick.x) + 36});
            distance = std::max({distance, vertical * 2.2f, horizontal * 1.5f});
        }
        distance = std::min(distance, 1040.f);
        if (distance_ != distance && !manual_) fit_ = true;
        distance_ = distance;
        mode.lens = BattleScenePaperRenderer::Lens{distance, distance * .492f, angle_ * std::numbers::pi_v<float> / 180};
    }
    BattleSceneHades::PreviewFighter actor{fighterId_, facing_, style_, frame_};
    if (testHit_ && !plane_.shadowOnly)
    {
        actor.impactFrom = float(hitFrom_ * 45);
        actor.rawImpact = rawHit_;
        actor.impactStep = shotStep_;
    }
    scene_.previewFighters(mode, std::span(&actor, 1), &plane_);
    paper_ = scene_.paperView();
    checkFrame_ = true;
}

void FighterEditor::update()
{
    auto& poses = group_->info_.fighterPoses;
    if (compare_ == Original) poses.clear();
    else
    {
        poses.resize(group_->getTextureCount());
        poses[index_] = live_.resolve(scale());
        const auto& pairs = group_->info_.fighterPairs;
        if (!pairs.empty()) poses[pairs[index_]] = mirrorFighterPose(poses[index_]);
    }
}

void FighterEditor::step(int delta)
{
    replaying_ = false;
    frame_ = (frame_ + layout_.counts[style_] + delta) % layout_.counts[style_];
    pose();
}

void FighterEditor::showShot(int step)
{
    if (!testHit_ || plane_.shadowOnly) return;
    playing_ = replaying_ = false;
    shotStep_ = std::clamp(step, -17, 12);
    reframe();
}

void FighterEditor::seek(int index)
{
    for (int s = 0; s < int(layout_.counts.size()); ++s)
    {
        if (index < 4 * layout_.counts[s])
        {
            style_ = s;
            facing_ = index / layout_.counts[s];
            frame_ = index % layout_.counts[s];
            pose();
            return;
        }
        index -= 4 * layout_.counts[s];
    }
    std::unreachable();
}

void FighterEditor::controls()
{
    const auto button = [this](UiRect r, std::string label, UiAction action, std::optional<Icon> icon = {},
        bool primary = false) {
        auto* b = addChild<Button>(std::move(label), r, Ui::Type::metadata, primary, icon);
        b->onClick(std::move(action));
        return b;
    };
    const auto pack = [this](int dir) { return [this, dir](UiFlow ui) { return switchPack(ui, dir); }; };
    button({126, 10, 38, 40}, "", pack(-1), Icon::Left);
    fighterButton_ = button({170, 10, 82, 40}, "", pack(0), Icon::List);
    button({258, 10, 38, 40}, "", pack(1), Icon::Right);
    const auto camera = [this](bool paper, int turn) {
        return [this, paper, turn] {
            paper_ = paper;
            angle_ = (angle_ + turn + 360) % 360;
            fit_ = true;
            pose();
        };
    };
    paperButton_ = button({312, 10, 68, 40}, "立體", camera(true, 0));
    classicButton_ = button({384, 10, 68, 40}, "平面", camera(false, 0));
    turns_[0] = button({468, 10, 40, 40}, "", camera(true, -15), Icon::Left);
    turns_[1] = button({572, 10, 40, 40}, "", camera(true, 15), Icon::Right);
    button({632, 10, 40, 40}, "−", [this] { zoom(.8f, Stage.center()); });
    button({744, 10, 40, 40}, "+", [this] { zoom(1.25f, Stage.center()); });
    UiAction fit = [this] { fit_ = true; reframe(); };
    button({790, 10, 60, 40}, "全景", fit);
    button({862, 10, 44, 40}, "", [this](UiFlow ui) { return help(ui); }, Icon::Help);
    UiAction undo = [this] { history(false); }, redo = [this] { history(true); }, write = [this] { save(); };
    undo_ = button({Inspector, 10, 64, 40}, "復原", undo);
    redo_ = button({1012, 10, 64, 40}, "重做", redo);
    save_ = button({1086, 10, 100, 40}, "儲存", write, Icon::Save, true);
    onBack([this](UiFlow ui) { return exit(ui); });
    button({1194, 10, 68, 40}, "離開", backAction());
    constexpr std::array modes{"編輯", "已儲存", "未校準"};
    for (int i = 0; i < 3; ++i)
        comparison_[i] = button({16 + i * 86, 507, 80, 36}, modes[i], [this, i] { comparison(Compare(i)); });
    UiAction toggle = [this] { guides_ = !guides_; };
    guidesButton_ = button({300, 507, 90, 36}, "標記", toggle, Icon::Eye);
    UiAction shadow = [this] { replaying_ = false; plane_.shadowOnly = !plane_.shadowOnly; reframe(); };
    shadowButton_ = button({396, 507, 102, 36}, "只看影子", shadow);
    detailButton_ = button({504, 507, 102, 36}, "腳部特寫", [this] { detail_ = !detail_; });
    UiAction testHit = [this] {
        testHit_ = !testHit_;
        if (testHit_) plane_.shadowOnly = false;
        playing_ = replaying_ = false;
        shotStep_ = 0;
        rawHit_ = false;
        reframe();
    };
    testHitButton_ = button({612, 507, 66, 36}, "試擊", testHit);
    for (int i = 0; i < 2; ++i)
        hitTurns_[i] = button({684 + i * 106, 507, 36, 36}, "", [this, i] {
            hitFrom_ = (hitFrom_ + (i ? 1 : 7)) % 8;
            reframe();
        }, i ? Icon::Right : Icon::Left);
    rawHitButton_ = button({832, 507, 76, 36}, "原落點", [this] { rawHit_ = !rawHit_; reframe(); });
    UiAction replay = [this] {
        if (!testHit_ || plane_.shadowOnly) return;
        playing_ = false;
        replaying_ = !replaying_;
        if (replaying_ && shotStep_ >= 0) shotStep_ = -17;
        reframe();
    };
    UiAction earlier = [this] { showShot(shotStep_ - 1); }, later = [this] { showShot(shotStep_ + 1); };
    shotBack_ = button({646, 76, 40, 36}, "", earlier, Icon::Left);
    shotPlay_ = button({690, 76, 86, 36}, "重播", replay);
    shotNext_ = button({780, 76, 40, 36}, "", later, Icon::Right);
    shotContact_ = button({824, 76, 82, 36}, "命中", [this] { showShot(0); });
    for (int i = 0; i < 4; ++i)
    {
        const int dir = Facings[i];
        directions_[dir] = button({16 + i * 63, 558, 58, 36}, FacingNames[dir], [this, dir] {
            facing_ = dir;
            pose();
        });
    }
    for (int i = 0; i < 5; ++i)
        styles_[i] = button({326 + i * 46, 558, 42, 36}, chessMagicTypeLabel(i), [this, i] {
            frame_ = 0;
            style_ = i;
            fit_ = true;
            pose();
        });
    UiAction prev = [this] { playing_ = false; step(-1); }, next = [this] { playing_ = false; step(1); };
    UiAction play = [this] { replaying_ = false; playing_ = !playing_; };
    button({710, 558, 42, 36}, "", prev, Icon::Left);
    play_ = button({758, 558, 96, 36}, "播放", play);
    button({860, 558, 46, 36}, "", next, Icon::Right);
    for (int i = 0; i < StripCount; ++i)
    {
        strip_[i] = addChild<UiRegion>();
        strip_[i]->onClick([this, i] {
            playing_ = false;
            frame_ = stripStart() + i;
            pose();
        });
    }
    UiAction toggleLog = [this] {
        showLog_ = !showLog_;
        revealStep();
    };
    logButton_ = button({1050, 70, 114, 36}, "編輯紀錄", toggleLog, Icon::List);
    older_ = button({1158, 116, 48, 36}, "", [this] { scrollLog(-LogRows); }, Icon::Up);
    newer_ = button({1214, 116, 48, 36}, "", [this] { scrollLog(LogRows); }, Icon::Down);
    for (int i = 0; i < LogRows; ++i)
    {
        logRows_[i] = addChild<UiRegion>(UiGeometry::gridCell(LogArea, i, 1, LogRows, {0, 4}));
        logRows_[i]->onClick([this, i] {
            playing_ = false;
            seek(doc_->jump(logStart_ + i));
        });
    }
    constexpr std::array contacts{"騰空", "單腳", "雙腳"};
    for (int i = 0; i < 3; ++i)
        contact_[i] = button({Inspector + i * 109, 116, 102, 36}, contacts[i], [this, i] { contact(i); });
    for (int i = 0; i < 5; ++i)
    {
        tools_[i] = addChild<UiRegion>(UiRect{Inspector, 164 + i * 44, i == CropBox ? 244 : 320, 38});
        tools_[i]->onClick([this, i] { use(Tool(i)); });
    }
    autoCrop_ = button({1192, 340, 70, 38}, "自動", [this] {
        live_.shadow = {};
        commit();
    });
    constexpr std::array arrows{Icon::Left, Icon::Up, Icon::Down, Icon::Right};
    constexpr int dx[]{-1, 0, 0, 1}, dy[]{0, -1, 1, 0};
    for (int i = 0; i < 4; ++i)
        nudge_[i] = button({1054 + i * 53, 390, 49, 36}, "", [this, x = dx[i], y = dy[i]] { nudge(x, y); }, arrows[i]);
    const auto resize = [this](int sign) {
        return [this, sign] {
            const float next = sign ? std::clamp(std::round(doc_->scale() * 1000 + sign * 5) / 1000, .25f, 3.f)
                                    : doc_->savedScale();
            if (!canResize(next)) return;
            doc_->resize(next, index_);
            revealStep();
            update();
            reframe();
        };
    };
    size_[0] = button({1054, 444, 40, 36}, "−", resize(-1));
    resetScale_ = button({1100, 444, 116, 36}, "", resize(0));
    size_[1] = button({1222, 444, 40, 36}, "+", resize(1));
    for (int i = 0; i < 2; ++i)
        scope_[i] = button({Inspector + i * 132, 530, i ? 188 : 126, 38}, "僅此格", [this, i] { wholeRange_ = i; });
    reset_ = button({Inspector, 578, 320, 36}, "還原本格", [this] {
        doc_->change(index_, doc_->savedMarks(index_), false);
        revealStep();
        pose();
    }, Icon::Refresh);

    onShortcut(SDLK_SPACE, play);
    onShortcut(SDLK_A, prev);
    onShortcut(SDLK_D, next);
    onShortcut(SDLK_Z, undo);
    onShortcut(SDLK_Y, redo);
    onShortcut(SDLK_L, toggleLog);
    onShortcut(SDLK_S, write);
    onShortcut(SDLK_G, toggle);
    onShortcut(SDLK_H, shadow);
    onShortcut(SDLK_T, testHit);
    onShortcut(SDLK_R, replay);
    onShortcut(SDLK_J, earlier);
    onShortcut(SDLK_K, later);
    onShortcut(SDLK_F, fit);
    onShortcut(SDLK_Q, camera(true, -15));
    onShortcut(SDLK_E, camera(true, 15));
    onShortcut(SDLK_B, [this] { comparison(compare_ == Edit ? Saved : Edit); });
    onShortcut(SDLK_M, [this] { facing_ ^= 2; pose(); });
    onShortcut(SDLK_1, [this] { use(NearFoot); });
    onShortcut(SDLK_2, [this] { use(FarFoot); });
    onShortcut(SDLK_3, [this] { use(Position); });
    onShortcut(SDLK_4, [this] { use(Selection); });
    onShortcut(SDLK_5, [this] { use(CropBox); });
}

void FighterEditor::layout()
{
    logButton_->text = showLog_ ? "回到工具" : "編輯紀錄";
    logButton_->selected = showLog_;
    for (const auto* group : {&scope_, &size_})
        for (auto* b : *group) b->setVisible(!showLog_);
    for (auto* b : {reset_, autoCrop_, resetScale_}) b->setVisible(!showLog_);
    for (auto* b : tools_) b->setVisible(!showLog_);
    for (auto* b : contact_) b->setVisible(!showLog_);
    for (auto* b : nudge_) b->setVisible(!showLog_);
    older_->setVisible(showLog_);
    newer_->setVisible(showLog_);
    older_->setEnabled(logStart_ > 0);
    newer_->setEnabled(logStart_ + LogRows <= int(doc_->edits().size()));
    for (int i = 0; i < LogRows; ++i)
    {
        logRows_[i]->setVisible(showLog_ && logStart_ + i <= int(doc_->edits().size()));
        logRows_[i]->setEnabled(compare_ == Edit && !doc_->edits().empty());
    }
    fighterButton_->text = std::format("{:03}", fighterId_);
    paperButton_->selected = paper_;
    classicButton_->selected = !paper_;
    for (auto* turn : turns_) turn->setEnabled(paper_);
    for (int i = 0; i < int(directions_.size()); ++i) directions_[i]->selected = facing_ == i;
    for (int i = 0; i < int(styles_.size()); ++i)
    {
        styles_[i]->setEnabled(layout_.counts[i] > 0);
        styles_[i]->selected = style_ == i;
    }
    for (int i = 0; i < 3; ++i)
    {
        comparison_[i]->selected = compare_ == i;
        contact_[i]->setEnabled(editable());
        contact_[i]->selected = compare_ != Original && live_.feet.size() == i;
    }
    contact_[1]->text = live_.feet.size() == 2 ? (tool_ == FarFoot ? "只留遠腳" : "只留近腳") : "單腳";
    shadowButton_->selected = plane_.shadowOnly;
    testHitButton_->selected = testHit_;
    rawHitButton_->setVisible(testHit_ && !plane_.shadowOnly);
    rawHitButton_->selected = rawHit_;
    for (auto* b : hitTurns_) b->setVisible(testHit_ && !plane_.shadowOnly);
    for (auto* b : {shotBack_, shotPlay_, shotNext_, shotContact_}) b->setVisible(testHit_ && !plane_.shadowOnly);
    shotPlay_->text = replaying_ ? "暫停" : shotStep_ < 0 ? "播放" : "重播";
    shotPlay_->selected = replaying_;
    shotBack_->setEnabled(shotStep_ > -17);
    shotNext_->setEnabled(shotStep_ < 12);
    shotContact_->selected = shotStep_ == 0;
    guidesButton_->selected = guides_;
    detailButton_->selected = detail_;
    for (int i = 0; i < int(tools_.size()); ++i)
        tools_[i]->setEnabled(compare_ == Edit && (i >= Position || i < int(live_.feet.size())));
    autoCrop_->setEnabled(editable() && live_.shadow.w);
    for (auto* b : nudge_) b->setEnabled(editable());
    for (auto* b : size_) b->setEnabled(editable());
    resetScale_->text = std::format("{:.1f} %", scale() * 100);
    resetScale_->setEnabled(editable() && doc_->savedScale() != doc_->scale());
    auto [first, last] = doc_->range(index_);
    scope_[1]->text = std::format("同姿勢 {:03}–{:03}", first, last);
    for (int i = 0; i < 2; ++i)
    {
        scope_[i]->setEnabled(editable());
        scope_[i]->selected = wholeRange_ == bool(i);
    }
    undo_->setEnabled(compare_ == Edit && doc_->canUndo());
    redo_->setEnabled(compare_ == Edit && doc_->canRedo());
    save_->setEnabled(compare_ == Edit && doc_->dirty());
    reset_->setEnabled(editable() && doc_->marks(index_) != doc_->savedMarks(index_));
    play_->text = playing_ ? "暫停" : "播放";
    play_->selected = playing_;
    for (int i = 0; i < StripCount; ++i)
    {
        strip_[i]->setVisible(i < layout_.counts[style_]);
        strip_[i]->setFrame(UiGeometry::gridCell({16, 604, 892, 100}, i, StripCount, 1, {6, 0}));
    }
}

void FighterEditor::message(std::string text)
{
    notice_ = std::move(text);
    noticeUntil_ = Engine::getTicks() + 4300;
}

UiTask<> FighterEditor::switchPack(UiFlow ui, int delta)
{
    playing_ = false;
    int next;
    if (delta)
    {
        const int i = int(std::ranges::find(fighterIds_, fighterId_) - fighterIds_.begin());
        next = fighterIds_[(i + int(fighterIds_.size()) + delta) % fighterIds_.size()];
    }
    else
    {
        FighterPicker list(fighterIds_, fighterId_, content_, aliases_);
        next = co_await ui.run(list);
    }
    if (next == fighterId_) co_return;
    if (doc_->dirty() && !co_await confirmChessAction(ui, {"放棄尚未儲存的變更？", "放棄並切換", "繼續編輯",
        std::format("目前正在編輯武者 {:03}。切換至 {:03} 會捨棄本次修改。", fighterId_, next), true})) co_return;
    try { load(next); }
    catch (const std::exception& e) { message(e.what()); }
}

UiTask<> FighterEditor::exit(UiFlow ui)
{
    playing_ = false;
    if (doc_->dirty() && !co_await confirmChessAction(ui, {"放棄尚未儲存的變更？", "放棄並離開", "繼續編輯",
        "回到編輯畫面按「儲存」可保留本次校準。", true})) co_return;
    complete();
}

UiTask<> FighterEditor::help(UiFlow ui)
{
    playing_ = false;
    const std::string text =
        "武者校準　操作說明\n\n"
        "拖曳腳底圓點或數字，讓每隻著地的腳接上影子。\n"
        "拖曳人物調整站位，拉動頭頂紫色把手調整整套比例。\n"
        "拖曳藍框邊緣移動固定大小的點選區。腳部特寫也能拖曳。\n"
        "選「投影範圍」拖動綠框四角，排除不該投影的特效。\n"
        "數字 1–5 選工具，方向鍵微調。拖曳空地平移，滾輪縮放。\n\n"
        "M 左右換向，兩側同步編輯。Q / E 旋轉　F 全景　G 標記　H 只看影子\n"
        "T 試擊，左右按鈕切換來向。按「原落點」比對修正前後。\n"
        "試擊時按 R 慢速重播，J / K 逐格查看飛行和命中。\n"
        "A / D 前後格　空白鍵 播放　B 比對存檔　Z 復原　Y 重做\n\n"
        "調整比例會影響整套動作。點擊百分比可還原已儲存的比例。\n"
        "L 開啟編輯紀錄，點選步驟可往返最近 128 步。\n"
        "按 S 儲存至原始校準檔，重新打包後套用到一般戰鬥。";
    co_await showChessMessage(ui, text, 18);
}

UiTask<> FighterEditor::tick(UiFlow ui)
{
    int ticks{};
    for (;;)
    {
        co_await ui.nextAnimationTick();
        if ((!playing_ && !replaying_) || !isInputOwner() || drag_) ticks = 0;
        else if (replaying_)
        {
            if (++ticks >= 4)
            {
                ticks = 0;
                if (++shotStep_ > 12) showShot(0);
                else reframe();
            }
        }
        else if (++ticks == 6)
        {
            ticks = 0;
            step(1);
        }
    }
}

void FighterEditor::comparison(Compare mode)
{
    compare_ = mode;
    pose();
}

void FighterEditor::use(Tool tool)
{
    if (compare_ != Edit || (tool <= FarFoot && int(live_.feet.size()) <= tool)) return;
    playing_ = false;
    guides_ = true;
    tool_ = tool;
}

void FighterEditor::contact(int count)
{
    if (count == int(live_.feet.size())) return;
    if (count == 1 && tool_ == FarFoot && live_.feet.size() == 2)
        live_.feet.erase(live_.feet.begin());
    if (count < int(live_.feet.size())) live_.feet.resize(count);
    const auto r = crop();
    if (count > 0 && live_.feet.empty()) live_.feet.push_back(constrainSole(live_.root, r));
    if (count == 2)
    {
        const auto foot = live_.feet.front();
        const float x = foot.x + (foot.x < r.center().x ? 20.f : -20.f);
        live_.feet.push_back(constrainSole({x, foot.y - 8}, r));
    }
    if (!canGround(live_, scale()))
    {
        live_ = doc_->marks(index_);
        return;
    }
    commit();
    use(live_.feet.empty() ? Position : live_.feet.size() == 1 ? NearFoot : FarFoot);
}

bool FighterEditor::canGround(const FighterMarks& marks, float scale)
{
    // Above the lowest Paper camera's horizon the view ray cannot intersect
    // the floor. Keep such poses airborne instead of saving a broken shadow.
    for (auto p : marks.feet)
        if ((marks.root.y - p.y) * scale >= BattleSceneRenderMath::PaperCameraMinHeight)
        {
            message("落腳點過高，請調整站位或選擇騰空");
            return false;
        }
    return true;
}

bool FighterEditor::canResize(float scale)
{
    for (int i = 0; i < group_->getTextureCount(); ++i)
        if (!canGround(doc_->marks(i), scale)) return false;
    return true;
}

void FighterEditor::commit()
{
    if (!live_.valid())
    {
        live_ = doc_->marks(index_);
        message("兩腳需分開，落點必須留在投影範圍內");
    }
    else
    {
        doc_->change(index_, live_, wholeRange_);
        revealStep();
    }
    update();
    checkFrame_ = true;
}

void FighterEditor::history(bool redo)
{
    if (compare_ != Edit || !(redo ? doc_->canRedo() : doc_->canUndo())) return;
    playing_ = false;
    seek(redo ? doc_->redo() : doc_->undo());
    revealStep();
}

void FighterEditor::scrollLog(int rows)
{
    const int last = std::max(0, int(doc_->edits().size()) + 1 - LogRows);
    logStart_ = std::clamp(logStart_ + rows, 0, last);
}

void FighterEditor::revealStep()
{
    logStart_ = std::clamp(logStart_, doc_->cursor() - LogRows + 1, doc_->cursor());
    scrollLog(0);
}

void FighterEditor::save()
{
    if (!doc_->dirty() || compare_ != Edit) return;
    playing_ = false;
    try
    {
        doc_->save();
        message(std::format("已儲存 fight{:03}.json，重新打包後生效", fighterId_));
    }
    catch (const std::exception& e) { message(e.what()); }
}

UiPoint FighterEditor::local(UiPoint value) const
{
    auto p = value - live_.root;
    return {p.x * scale(), p.y * scale()};
}

UiRect FighterEditor::bounds() const
{
    const auto* t = texture(index_);
    const auto r = t->logicalBounds(t->shadowFootprint().solidBounds);
    return {r.x - t->dx, r.y - t->dy, r.w, r.h};
}

void FighterEditor::moveMark(Handle handle, const FighterMarks& before, UiPoint delta)
{
    auto sourceDelta = UiPoint{std::round(delta.x / scale()), std::round(delta.y / scale())};
    auto next = before;
    if (handle.tool == Resize)
    {
        const float height = std::max(12.f, before.root.y - bounds().y);
        const auto nextScale = std::clamp(std::round((doc_->scale() - delta.y / height) * 1000) / 1000, .25f, 3.f);
        if (!canResize(nextScale)) return;
        drag_->scale = nextScale;
        update();
        return;
    }
    if (handle.tool == Position)
        next.root = before.root - sourceDelta;
    else if (handle.tool == Selection)
        next.pick = before.pick + UiPoint{std::round(delta.x), std::round(delta.y)};
    else if (handle.tool == CropBox)
    {
        const auto r = before.shadow.w ? before.shadow : bounds();
        const int x = int(sourceDelta.x), y = int(sourceDelta.y);
        if (x == 0 && y == 0) next.shadow = before.shadow;
        else if (!handle.corner) next.shadow = {r.x + x, r.y + y, r.w, r.h};
        else
        {
            const bool left = handle.corner == 1 || handle.corner == 4;
            const bool top = handle.corner < 3;
            next.shadow = {r.x + (left ? x : 0), r.y + (top ? y : 0),
                r.w + (left ? -x : x), r.h + (top ? -y : y)};
        }
    }
    else
    {
        next.feet[handle.tool] = constrainSole(before.feet[handle.tool] + sourceDelta, crop());
        tool_ = handle.tool;
        if (next.feet.size() == 2 && next.feet[0].y < next.feet[1].y)
        {
            std::swap(next.feet[0], next.feet[1]);
            tool_ = handle.tool == NearFoot ? FarFoot : NearFoot;
        }
    }
    if (!next.valid())
    {
        message("兩腳需分開，落點必須留在投影範圍內");
        return;
    }
    if (!canGround(next, scale())) return;
    const auto r = bounds();
    if (next.shadow.w && !UiGeometry::intersection(next.shadow, r))
    {
        message("投影範圍需涵蓋人物");
        return;
    }
    live_ = std::move(next);
    update();
}

void FighterEditor::nudge(int dx, int dy)
{
    if (!editable() || drag_) return;
    const auto step = tool_ == Selection ? 1.f : scale();
    moveMark({tool_}, live_, {dx * step, dy * step});
    commit();
}

bool FighterEditor::onNavigate(UiNavigation nav)
{
    if (drag_) return true;
    if (nav.dx() || nav.dy())
    {
        nudge(nav.dx(), nav.dy());
        return true;
    }
    if (nav.isPage())
    {
        playing_ = false;
        step(nav.step());
        return true;
    }
    return false;
}

void FighterEditor::zoom(float multiplier, UiPoint pivot)
{
    fit_ = false;
    manual_ = true;
    const auto before = view_.fromUi(pivot);
    view_.zoom = std::clamp(view_.zoom * multiplier, .6f, 12.f);
    view_.center = view_.center + (before - view_.fromUi(pivot));
}

Handle FighterEditor::hitAt(UiPoint p) const
{
    Handle hit{Pan};
    if (!editable() || !guides_) return hit;
    if (detail_ && detailFrame_.contains(p))
    {
        float best = 30;
        for (int i = 0; i < int(live_.feet.size()); ++i)
        {
            const auto sole = closeup_.toUi(plane_.project(local(live_.feet[i])));
            const float distance = p.distanceTo(sole);
            if (distance > best) continue;
            hit = {Tool(i), sole};
            best = distance;
        }
        return hit;
    }
    float best = 15;
    for (const auto& h : handles_)
    {
        const float distance = p.distanceTo(h.point);
        if (distance > best) continue;
        best = distance;
        hit = h;
    }
    if (hit.tool != Pan) return hit;
    const auto q = view_.fromUi(p);
    const auto source = plane_.unproject(q);
    const auto pixel = live_.root + UiPoint{source.x / scale(), source.y / scale()};
    if (tool_ == CropBox) return crop().contains(pixel) ? Handle{CropBox, p} : hit;
    if (scene_.pieceHitTargets().empty()) return hit;
    const auto r = scene_.pieceHitTargets().front().frame;
    const float margin = std::min({q.x - r.x, q.y - r.y, r.x + r.w - q.x, r.y + r.h - q.y}) * view_.zoom;
    if (std::abs(margin) <= 7 || (r.contains(q) && tool_ == Selection)) return {Selection, p};
    if (!plane_.shadowOnly && (bounds().contains(pixel) || (tool_ == Position && r.contains(q)))) return {Position, p};
    return hit;
}

Widget::PointerResult FighterEditor::onPointerEvent(const PointerEvent& event)
{
    using enum PointerPhase;
    const auto p = event.uiPosition;
    if (event.phase == Wheel && showLog_ && LogArea.contains(p))
    {
        scrollLog(event.wheel.y > 0 ? -1 : 1);
        return PointerResult::Handled;
    }
    if (event.phase == Cancel)
    {
        if (drag_)
        {
            live_ = drag_->initial;
            if (drag_->handle.tool == Pan) view_ = drag_->view;
            drag_.reset();
            update();
        }
        return PointerResult::Handled;
    }
    if (!drag_ && Stage.contains(p) && event.insidePresent)
    {
        if (event.phase == Wheel)
        {
            zoom(std::pow(1.15f, event.wheel.y), p);
            return PointerResult::Handled;
        }
        if (event.phase == ButtonDown && event.button == SDL_BUTTON_LEFT)
        {
            const auto hit = hitAt(p);
            const bool detail = detail_ && detailFrame_.contains(p);
            if (detail && hit.tool == Pan) return PointerResult::Handled;
            if (hit.tool != Pan) use(hit.tool == Resize ? Position : hit.tool);
            drag_ = Gesture{hit, p, detail ? closeup_ : view_, live_, detail, scale()};
            return PointerResult::Captured;
        }
    }
    if (!drag_ || (event.phase != Motion && event.phase != ButtonUp)) return PointerResult::Ignored;
    const auto& g = *drag_;
    const auto from = g.view.fromUi(g.start);
    const auto to = g.view.fromUi(p);
    if (g.handle.tool == Pan)
    {
        view_.center = g.view.center + (from - to);
        if (p != g.start) manual_ = true;
    }
    else
    {
        // Labels and handles can sit beside a tiny boot. Preserve the grab
        // offset instead of jumping to the cursor when it is pressed.
        const auto origin = g.view.fromUi(g.handle.point);
        moveMark(g.handle, g.initial, plane_.unproject(origin + (to - from)) - plane_.unproject(origin));
    }
    if (event.phase == ButtonUp)
    {
        const auto tool = g.handle.tool;
        if (g.handle.tool == Resize)
        {
            doc_->resize(g.scale, index_);
            revealStep();
        }
        else if (g.handle.tool != Pan) commit();
        drag_.reset();
        if (tool == Resize || tool == Position || tool == Selection) reframe();
    }
    return PointerResult::Handled;
}

void FighterEditor::fit()
{
    // Include the actual projected caster mesh, the whole trimmed sprite and
    // the selection rectangle. Keep this view stable while stepping or dragging.
    auto lo = plane_.origin, hi = lo;
    auto extend = [&](UiPoint p) {
        lo.x = std::min(lo.x, p.x);
        lo.y = std::min(lo.y, p.y);
        hi.x = std::max(hi.x, p.x);
        hi.y = std::max(hi.y, p.y);
    };
    for (auto p : plane_.shadow) extend(p);
    const auto* t = texture(index_);
    for (int x : {-t->dx, t->w - t->dx})
        for (int y : {-t->dy, t->h - t->dy})
            extend(plane_.project(local({float(x), float(y)})));
    for (const auto& hit : scene_.pieceHitTargets())
    {
        const auto [x, y, w, h] = hit.frame;
        extend({x, y});
        extend({x + w, y + h});
    }
    const auto safe = UiGeometry::inset(Stage, 16);
    if (fit_ || (!manual_ && (!safe.contains(view_.toUi(lo)) || !safe.contains(view_.toUi(hi)))))
    {
        view_.center = {(lo.x + hi.x) / 2, (lo.y + hi.y) / 2};
        view_.zoom = std::min((Stage.w - 128) / (hi.x - lo.x), (Stage.h - 64) / (hi.y - lo.y));
        manual_ = false;
    }
    fit_ = false;
    checkFrame_ = false;
}

void FighterEditor::drawHandle(Handle h)
{
    auto* ui = UIRenderer::getInstance();
    const auto p = h.point;
    const auto color = h.tool == Resize ? Root : Colors[h.tool];
    const int x = int(std::round(p.x)), y = int(std::round(p.y));
    handles_.push_back(h);
    if (h.tool == Resize)
    {
        Ui::panel(x - 19, y - 9, 38, 18, Ui::detailFill);
        for (int i : {-2, 2}) ui->fillRoundedRect(color, x - 12, y + i - 1, 24, 2, 1);
        return;
    }
    if (h.tool == CropBox)
    {
        ui->fillRoundedRect(Ui::detailFill, x - 7, y - 7, 14, 14, 2);
        ui->fillRoundedRect(color, x - 5, y - 5, 10, 10, 2);
        return;
    }
    if (h.tool == Position || h.tool == Selection)
    {
        const auto stroke = [&](Color c, int radius, int weight) {
            ui->fillColor(c, x - radius, y - weight, radius * 2 + 1, weight * 2 + 1);
            ui->fillColor(c, x - weight, y - radius, weight * 2 + 1, radius * 2 + 1);
        };
        stroke(Ui::detailFill, 13, 2);
        stroke(color, 12, 1);
        return;
    }
    const int sign = live_.feet.size() == 2 && live_.feet[h.tool].x < live_.feet[1 - h.tool].x ? -1 : 1;
    const int lx = x + sign * 52;
    const int ly = y + (h.tool == NearFoot ? 14 : -14);
    ui->drawLine(Ui::detailFill, {p.x, p.y + 1}, {float(lx), float(ly + 1)});
    ui->drawLine(color, p, {float(lx), float(ly)});
    ui->drawRoundedRect(Ui::detailFill, x - 7, y - 7, 15, 15, 7);
    ui->drawRoundedRect(color, x - 6, y - 6, 13, 13, 6);
    ui->fillRoundedRect(color, x - 2, y - 2, 5, 5, 2);
    const UiRect tab{lx - 13, ly - 13, 27, 27};
    Ui::panel(tab, tool_ == h.tool ? color : Ui::detailFill);
    Ui::controlLabel(tab, std::to_string(h.tool + 1), 16, tool_ == h.tool ? Ui::darkLabel : color);
    handles_.push_back({h.tool, tab.center()});
}

void FighterEditor::drawGuides()
{
    auto* ui = UIRenderer::getInstance();
    if (!scene_.pieceHitTargets().empty())
    {
        const auto [x, y, w, h] = scene_.pieceHitTargets().front().frame;
        const auto a = view_.toUi({x, y}), b = view_.toUi({x + w, y + h});
        const int l = int(a.x), t = int(a.y), width = int(b.x - a.x), height = int(b.y - a.y);
        const bool selected = tool_ == Selection && compare_ == Edit;
        ui->drawRoundedRect({Pick.r, Pick.g, Pick.b, Uint8(selected ? 255 : 140)}, l, t, width, height, 1);
        for (int dx : {0, width - 2})
            for (int dy : {0, height - 2})
            {
                ui->fillColor(Pick, l + (dx ? width - 13 : 0), t + dy, 13, 2);
                ui->fillColor(Pick, l + dx, t + (dy ? height - 13 : 0), 2, 13);
            }
        if (selected) drawHandle({Selection, view_.toUi({x + w * .5f, y + h * .5f})});
    }
    if (compare_ == Original) return;
    if (tool_ == CropBox)
    {
        auto [x, y, w, h] = crop();
        std::array corners{screen({float(x), float(y)}), screen({float(x + w), float(y)}),
            screen({float(x + w), float(y + h)}), screen({float(x), float(y + h)})};
        for (int i = 0; i < 4; ++i)
        {
            ui->drawLine(Crop, corners[i], corners[(i + 1) % 4]);
            drawHandle({CropBox, corners[i], i + 1});
        }
    }
    if (tool_ == Position)
    {
        drawHandle({Position, view_.toUi(plane_.origin)});
        auto p = screen({bounds().center().x, float(bounds().y)});
        p.y -= 16;
        drawHandle({Resize, p});
    }
    if (tool_ != CropBox)
        for (int i = 0; i < int(live_.feet.size()); ++i) drawHandle({Tool(i), screen(live_.feet[i])});
}

void FighterEditor::drawDetail()
{
    auto* ui = UIRenderer::getInstance();
    // The shadow can fill the opposite half of the stage. Keep the inset
    // away from the controls themselves and hold it still during a drag.
    if (!drag_ && guides_ && editable())
    {
        const auto obscures = [&](int x) {
            auto r = detailFrame_;
            r.x = x;
            r = UiGeometry::inset(r, -18);
            return std::ranges::any_of(handles_, [&](const Handle& h) { return r.contains(h.point); });
        };
        const int right = Stage.w - detailFrame_.w - 18;
        detailFrame_.x = obscures(18) && !obscures(right) ? right : 18;
    }
    Ui::panel(UiGeometry::inset(detailFrame_, -3), Ui::detailFill);
    ui->pushClip(detailFrame_);
    if (!drag_ || !drag_->detail)
    {
        const auto a = live_.feet.empty() ? plane_.origin : plane_.project(local(live_.feet.front()));
        const auto b = live_.feet.empty() ? plane_.origin : plane_.project(local(live_.feet.back()));
        const float zoom = std::min(detailFrame_.w / (std::abs(a.x - b.x) + 32 * plane_.scale.x),
            detailFrame_.h / (std::abs(a.y - b.y) + 32 * plane_.scale.y));
        closeup_ = {{(a.x + b.x) * .5f, (a.y + b.y) * .5f}, zoom, detailFrame_.center()};
    }
    const auto origin = closeup_.toUi({});
    ui->drawTexture(&canvas_, int(origin.x), int(origin.y), {}, int(1280 * closeup_.zoom), int(720 * closeup_.zoom));
    const auto& pointer = PointerInput::instance();
    if (editable() && guides_ && ((drag_ && drag_->detail)
        || (pointer.hasMouseHover() && detailFrame_.contains(pointer.logicalPointerUiPosition()))))
    {
        for (int i = 0; i < int(live_.feet.size()); ++i)
        {
            auto p = closeup_.toUi(plane_.project(local(live_.feet[i])));
            ui->drawRoundedRect(Colors[i], int(p.x) - 10, int(p.y) - 10, 20, 20, 10);
            ui->fillRoundedRect(Colors[i], int(p.x) - 2, int(p.y) - 2, 4, 4, 2);
        }
    }
    ui->popClip();
}

void FighterEditor::drawStage()
{
    auto* ui = UIRenderer::getInstance();
    if (fit_ || checkFrame_) fit();
    // The UI pass runs after the world is blitted. Borrow its completed
    // texture for the viewport and loupe, keeping both free of UI overlays.
    canvas_.loaded = true;
    canvas_.tex[0] = Engine::getInstance()->getMainTexture();
    canvas_.w = canvas_.tex[0]->w;
    canvas_.h = canvas_.tex[0]->h;
    auto origin = view_.toUi({});
    ui->pushClip(Stage);
    ui->drawTexture(&canvas_, int(origin.x), int(origin.y), {}, int(1280 * view_.zoom), int(720 * view_.zoom));
    handles_.clear();
    if (guides_) drawGuides();
    if (detail_) drawDetail();
    auto label = std::format("影格 {:03}  ·  {}", index_, FacingNames[facing_]);
    const auto& pairs = group_->info_.fighterPairs;
    if (!pairs.empty()) label += std::format("  ·  同步 {:03}", pairs[index_]);
    if (const auto repeat = doc_->repeatedFrame(index_))
    {
        label += std::format("{}{:03}", pairs.empty() ? "  ·  同步 " : " / ", *repeat);
        if (!pairs.empty()) label += std::format(" / {:03}", pairs[*repeat]);
    }
    Ui::panel(16, 76, displayTextAdvance(label, 16) + 28, 36, {25, 23, 22, 212});
    Ui::label(label, 16, 30, 86, Ui::ink);
    if (testHit_ && !plane_.shadowOnly)
    {
        Ui::panel(518, 76, 124, 36, {25, 23, 22, 212});
        const auto phase = shotStep_ == 0 ? std::string("命中當格")
            : std::format("命中{} {} 格", shotStep_ < 0 ? "前" : "後", std::abs(shotStep_));
        Ui::controlLabel({518, 76, 124, 36}, phase, 16, Ui::gold);
    }
    if (Engine::getTicks() < noticeUntil_)
    {
        Ui::panel(278, 450, 410, 36, Ui::detailFill);
        Ui::controlLabel({278, 450, 410, 36}, notice_, 16, Ui::gold);
    }
    ui->popClip();
}

void FighterEditor::drawStrip()
{
    auto* ui = UIRenderer::getInstance();
    Ui::label("動作", 16, 282, 568, Ui::muted);
    Ui::controlLabel({562, 558, 142, 36}, std::format("第 {} / {} 格", frame_ + 1, layout_.counts[style_]), 16, Ui::gold);
    for (int i = 0; i < StripCount && i < layout_.counts[style_]; ++i)
    {
        const int frame = i + stripStart(), index = picture(frame);
        const auto r = strip_[i]->bounds();
        auto state = strip_[i]->interaction();
        state.selected = frame == frame_;
        Ui::controlSurface(r, state);
        auto* t = texture(index);
        t->load();
        const auto b = t->logicalBounds(t->shadowFootprint().solidBounds);
        const float zoom = std::min(float(r.w - 10) / b.w, float(r.h - 32) / b.h);
        const int left = int(r.center().x - (b.x + b.w * .5f) * zoom);
        const int top = int(r.y + 5 + (r.h - 32) * .5f - (b.y + b.h * .5f) * zoom);
        ui->pushClip(r);
        ui->drawTexture(t, left + t->dx, top + t->dy, {}, int(t->w * zoom), int(t->h * zoom));
        ui->popClip();
        Ui::controlLabel({r.x, r.y + 73, r.w, 22}, std::format("{:03}", index), 16, state.selected ? Ui::gold : Ui::muted);
        const auto& m = doc_->marks(index);
        if (m != doc_->savedMarks(index)) ui->fillRoundedRect(Ui::gold, r.x + 6, r.y + 6, 7, 7, 3);
        for (int j = 0; j < int(m.feet.size()); ++j)
            ui->fillRoundedRect(Colors[j], r.x + r.w - 11, r.y + 6 + j * 9, 5, 5, 2);
    }
}

void FighterEditor::drawLog()
{
    const auto edits = doc_->edits();
    const auto cursor = doc_->cursor();
    Ui::label(std::format("目前第 {} / {} 步", cursor, edits.size()), 18, Inspector, 125, Ui::gold);
    for (int i = 0; i < LogRows && logStart_ + i <= int(edits.size()); ++i)
    {
        const auto step = logStart_ + i;
        const auto r = logRows_[i]->bounds();
        auto state = logRows_[i]->interaction();
        state.selected = cursor == step;
        Ui::controlSurface(r, state);
        const auto label = step ? describeEdit(edits[step - 1]) : EditLabel{"起點", "編輯紀錄的起始狀態"};
        const auto color = step > cursor ? Ui::muted : label.color;
        Ui::label(std::format("{:03}", step), 16, r.x + 9, r.y + 7, state.selected ? Ui::gold : Ui::muted);
        Ui::label(label.title, 16, r.x + 54, r.y + 7, color);
        if (step && !edits[step - 1].isScale())
        {
            const auto& e = edits[step - 1];
            const auto frames = e.first == e.last ? std::format("格 {:03}", e.first)
                : std::format("格 {:03}–{:03}", e.first, e.last);
            Ui::label(frames, 15, r.x + 142, r.y + 7, Ui::muted);
        }
        if (doc_->savedCursor() == step) Ui::label("已存", 15, r.x + 267, r.y + 7, Ui::positive);
        else if (step > cursor) Ui::label("重做", 15, r.x + 267, r.y + 7, Ui::muted);
        Ui::label(label.value, 16, r.x + 54, r.y + 28, step > cursor ? Ui::muted : Ui::ink, r.w - 60);
    }
    const auto tip = compare_ != Edit ? "比對中。選「編輯」返回工作版本。"
        : edits.empty() ? "拖曳一次記為一步。\n本次開啟最多保留 128 步。"
        : "點選紀錄回到該步。Z 復原，Y 重做。\n回到先前步驟再編輯會取代後續紀錄。";
    Ui::label(tip, 16, Inspector, 632, Ui::context, 320, 3, 6);
}

void FighterEditor::drawInspector()
{
    auto* ui = UIRenderer::getInstance();
    Ui::label(showLog_ ? "編輯紀錄" : "腳底接地", 22, Inspector, 78, Ui::gold);
    Ui::label(doc_->dirty() ? "尚未儲存" : "已儲存", 16, 1184, 82, doc_->dirty() ? Near : Ui::positive);
    auto file = std::format("fight{:03}.json", fighterId_);
    for (const auto& [alias, shared] : aliases_)
        if (shared == fighterId_) file += std::format("  ·  與 {:03} 共用", alias);
    Ui::label(file, 16, Inspector, 688, Ui::muted, 320);
    if (showLog_) return drawLog();
    for (int i = 0; i < 5; ++i)
    {
        auto* row = tools_[i];
        auto state = row->interaction();
        state.selected = tool_ == i && compare_ != Original;
        const auto r = row->bounds();
        Ui::controlSurface(r, state);
        const auto color = state.disabled && compare_ == Original ? Ui::muted : Colors[i];
        ui->fillRoundedRect(color, r.x + 10, r.y + 8, 4, 22, 2);
        Ui::label(std::format("{}   {}", i + 1, Names[i]), 16, r.x + 24, r.y + 11, color);
        std::string value = "—";
        if (i == CropBox)
        {
            value = live_.shadow.w ? std::format("{} × {}", live_.shadow.w, live_.shadow.h) : "全圖";
        }
        else if (compare_ != Original && (i >= Position || int(live_.feet.size()) > i))
        {
            const auto p = i == Selection ? live_.pick : i == Position ? live_.root : live_.feet[i];
            value = std::format("X {:>4}    Y {:>4}", p.x, p.y);
        }
        Ui::label(value, 16, r.x + 144, r.y + 11, Ui::ink, r.w - 148);
    }
    Ui::label("微調一格", 16, Inspector, 400, Ui::muted);
    Ui::label("整套比例", 16, Inspector, 454, Ui::muted);
    ui->fillColor(Ui::line, Inspector, 491, 320, 1);
    Ui::label("編輯範圍", 18, Inspector, 502, Ui::gold);
    constexpr std::array tips{
        "拖曳 1 號圓點至近腳鞋底。\n雙腳著地時，近腳在畫面下方。",
        "拖曳 2 號圓點至遠腳鞋底。\n腳底較高也可能是站得較遠。",
        "拖曳人物使站位對齊十字。\n上下拖動頭頂把手可調整整套比例。",
        "拖曳藍框移動點選區域。\n固定寬 72、高 120，不改變碰撞。",
        "拖曳綠框平移，拖動四角縮放。\n落腳點必須留在框內。"};
    const auto tip = compare_ != Edit ? "比對中。選「編輯」返回工作版本。"
        : playing_ ? "播放中。按空白鍵暫停後可進行編輯。" : tips[tool_];
    Ui::label(tip, 16, Inspector, 636, Ui::context, 320, 3, 6);
}

void FighterEditor::draw()
{
    auto* ui = UIRenderer::getInstance();
    ui->fillColor(Ui::detailFill, 0, 0, 1280, 720);
    drawStage();
    ui->fillColor({34, 31, 28, 255}, 924, 60, 356, 660);
    ui->fillColor(Ui::line, 924, 0, 1, 720);
    ui->fillColor(Ui::line, 0, 59, 1280, 1);
    ui->fillColor(Ui::line, 0, 550, 924, 1);
    Ui::label("武者校準", 22, 18, 19, Ui::gold);
    Ui::controlLabel({508, 10, 64, 40}, paper_ ? std::format("{}°", angle_) : "—", 16, Ui::context);
    Ui::controlLabel({672, 10, 72, 40}, std::format("{:.0f}%", view_.zoom * 100), 16, Ui::context);
    const auto& pointer = PointerInput::instance();
    const auto point = pointer.logicalPointerUiPosition();
    const auto tool = drag_ ? drag_->handle.tool
        : pointer.hasMouseHover() && Stage.contains(point) ? hitAt(point).tool : Pan;
    constexpr std::array hints{"拖曳近腳落點", "拖曳遠腳落點", "拖曳人物調整站位", "拖曳藍框移動點選區",
        "拖曳綠框調整投影範圍", "拖曳調整整套比例", "滾輪縮放  拖曳平移  M 換向"};
    if (testHit_ && !plane_.shadowOnly)
    {
        constexpr std::array from{"右", "右下", "下", "左下", "左", "左上", "上", "右上"};
        Ui::controlLabel({720, 507, 70, 36}, std::format("從{}", from[hitFrom_]), 16, Ui::context);
    }
    else Ui::label(hints[tool], 16, 690, 517, tool == Pan ? Ui::muted : Ui::context, 220);
    drawStrip();
    drawInspector();
}
}

UiTask<> runFighterEditor(UiSession& session, int fighterId, std::filesystem::path folder)
{
    UiFlow ui(session);
    std::string error;
    try
    {
        auto content = ChessApplicationSessionHost::instance().contentFor(Difficulty::Normal);
        ChessStandaloneBattleRequest request;
        request.battleSeed = 223;
        request.layout = PreparedChessBattleLayout::PvpArena;
        for (auto& team : request.teams)
        {
            team.pieces.push_back({.roleId = content->poolRoleIds().front(), .chessInstanceId = 1});
            team.formationSlots.assign(kChessFormationSlotCount, -1);
            team.formationSlots.front() = 1;
        }
        auto build = ChessStandaloneBattle::prepare(content, request, error);
        if (!build) throw std::runtime_error(error);
        auto game = std::move(*build).createSession();
        BattleSceneHades battle(*game);
        BattleAssetPreparation assets(*game, true);
        co_await assets.run(ui, *game, battle);
        auto world = ui.openWithoutInput(battle);
        FighterEditor editor(battle, *content, fighterId, std::move(folder));
        co_await ui.run(editor, editor.tick(ui));
        co_return;
    }
    catch (const std::exception& e)
    {
        error = std::string("無法開啟武者校準\n") + e.what();
    }
    SDL_Log("%s", error.c_str());
    co_await showChessMessage(ui, error, 18);
}

UiTask<> serveEditorClose(UiSession& session)
{
    for (;;)
    {
        co_await session.waitForCloseRequest();
        if (auto* view = session.inputOwner()) view->activate(view->backAction());
        else session.requestShutdown();
    }
}
}
#endif
