#pragma once

#include "BattleSceneControls.h"
#include <map>

struct PaperCameraTouchAction
{
    enum Type { None, ControlActivated, PanActivated, Pan, Pair, Tap } type{};
    UiPoint delta{};
    float previousSpan{}, currentSpan{};
    BattleControlPress press{};
};

class BattleScenePaperCameraTouch
{
public:
    PaperCameraTouchAction process(const PointerEvent& event, const BattleControlLayout& controls);
    void reset() { contacts_.clear(); panning_ = false; }
    std::size_t activeContactCount() const { return contacts_.size(); }

private:
    struct Contact
    {
        BattleControlPress press;
        UiPoint position;
        bool camera;
        bool armed;
    };

    void rebase();
    PaperCameraTouchAction move(Contact& finger, UiPoint point);
    std::map<TouchFingerKey, Contact> contacts_;
    bool panning_{};
};
