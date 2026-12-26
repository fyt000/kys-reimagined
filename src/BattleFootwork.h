#ifndef KYS_SRC_BATTLE_FOOTWORK_H
#define KYS_SRC_BATTLE_FOOTWORK_H

#include "Point.h"

#include <SDL3/SDL_rect.h>
#include <array>
#include <span>

namespace KysChess
{
struct FighterPose;
struct FighterRun;
namespace Battle
{
struct BattleRuntimeUnitRecord;
struct BattleRuntimeState;
}
}

// Measured once per battle tick. Both cameras sample the same progress, even
// if a fighter goes out of view or a paused frame is drawn several times.
struct BattleFootwork
{
    Pointf previous;
    Pointf approach;
    int targetId = -1;
    float previousRange{};
    // Negative while in guard. Once committed, measure from the first
    // planted stance in the same world units as the movement planner.
    float distance = -1.f;
    float period{};
    float weight{};
    bool fast{};

    void advance(const KysChess::Battle::BattleRuntimeUnitRecord& unit,
        const KysChess::Battle::BattleRuntimeState& runtime);
};

// All coordinates here are relative to the calibrated guard pivot, y down.
// The original order of the sole marks matters to the shadow projection.
struct BattleFootworkPose
{
    struct Leg
    {
        Pointf sole, hip, flexion, shift;
        float lift{}, rollSin{}, rollCos{};

        void solve(Pointf pelvis, Pointf groundShift, float height, float roll, float side);
        Pointf displacement(Pointf point, Pointf torso) const;
    };

    std::array<Leg, 2> legs;
    Pointf offset, direction;
    float sine{}, cosine{}, articulation{}, rise{}, echo{};

    static BattleFootworkPose sample(const BattleFootwork& motion, Pointf direction, bool facesRight,
        const KysChess::FighterPose& pose, std::span<const KysChess::FighterRun> runs, int dx, int dy);
    Pointf upper(Pointf point) const;
    Pointf transform(Pointf point) const;
    float lift(int foot) const;
    SDL_FPoint ground(int foot) const;
};

#endif // KYS_SRC_BATTLE_FOOTWORK_H
