#ifndef KYS_SRC_BATTLE_SCENE_CONTROLS_H
#define KYS_SRC_BATTLE_SCENE_CONTROLS_H

#include "PointerInput.h"
#include "Point.h"

#include <array>
#include <optional>
#include <span>
#include <vector>

enum class BattleControlId
{
    None,
    Speed,
    PaperView,
    CameraMode,
    Log,
    Pause,
    Surrender,
    ReplayTimeline,
    ReplayRestart,
    ReplayAutoSkip,
    InspectorPrevious,
    InspectorNext,
    InspectorBody,
    InspectorEffects,
    Count
};

class BattleControlLayout
{
public:
    void set(BattleControlId id, UiRect rect) { rects_[static_cast<size_t>(id)] = rect; }

    std::optional<UiRect> rect(BattleControlId id) const;
    BattleControlId hitTest(UiPoint point) const;

private:
    std::array<std::optional<UiRect>, static_cast<size_t>(BattleControlId::Count)> rects_{};
};

enum class BattleReplayToolbar { Hidden, Manual, AutoSkip };
BattleControlLayout makeBattleControlLayout(int uiWidth, BattleReplayToolbar replay = BattleReplayToolbar::Hidden);

inline constexpr int battleClockTop = 16;
inline constexpr int battleClockHeight = 32;

struct BattleInspectorPage
{
    int firstRow{ };
    int rowCount{ };
    int height{ };
};

// Fixed logical canvas; the left column owns its vertical space and the bottom bar does not shift with effect count.
struct BattleInspectorLayout
{
    static constexpr UiRect summary{ 304, 560, 960, 144 };
    // Reserve the bottom-left corner for browser floating window controls.
    static constexpr UiRect previous{ 104, 656, 40, 36 };
    static constexpr UiRect next{ 240, 656, 40, 36 };
    static constexpr int effectGap = 4;
    static constexpr int effectHeader = 36;
    static constexpr int effectFooter = 52;
    static constexpr int effectTop = battleClockTop + battleClockHeight + 12;
    static constexpr int effectBottom = 704;
    static constexpr int effectMaxHeight = effectBottom - effectTop;
    static constexpr int effectCapacity = effectMaxHeight - effectHeader - effectFooter;
    UiRect effects{ };
    std::vector<BattleInspectorPage> pages;
    int page{ };
};

BattleInspectorLayout makeBattleInspectorLayout(std::span<const int> cardHeights, int page);
void addBattleInspectorControls(BattleControlLayout& controls, const BattleInspectorLayout& inspector);

struct BattleScenePieceHitTarget
{
    int unitId{};
    UiFloatRect frame{};
};

int battleScenePieceAtPoint(std::span<const BattleScenePieceHitTarget> bodies, UiPoint point,
    std::span<const BattleScenePieceHitTarget> bars = {});

struct FormationGesture
{
    int source = -1;
    UiPoint start{}, point{};
    int dropTarget = -1;
    bool dragging{};

    void move(UiPoint position);
    int swapSource(int selected, int target, std::span<const int> allies) const;
};

class BattleSceneUnitStore;

// A fighter click temporarily overrides the camera mode. Pinning an inspector
// to read a tooltip should not start following the fighter.
class BattleViewFocus
{
public:
    int unitId() const { return unitId_; }
    bool pinned() const { return mode_ != Mode::Hover; }
    bool following() const { return mode_ == Mode::Follow; }
    bool autoCenter() const { return following() || autoCenter_; }
    std::optional<Pointf> followPosition(const BattleSceneUnitStore& units) const;

    void hover(int unitId);
    void inspect(int unitId);
    void select(int unitId);
    void pinInspector();
    void setAutoCenter(bool enabled);

private:
    enum class Mode { Hover, Inspect, Follow };
    int unitId_ = -1;
    Mode mode_ = Mode::Hover;
    bool autoCenter_{};
};

// Widget already matches device, button and lifetime for a primary pointer.
struct BattleControlPress
{
    BattleControlId control;
    UiPoint start;
    bool matches(const BattleControlLayout& layout, UiPoint release) const
    {
        return control != BattleControlId::None && control == layout.hitTest(release);
    }
};

#endif // KYS_SRC_BATTLE_SCENE_CONTROLS_H
