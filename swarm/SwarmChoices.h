#pragma once

#include "SwarmBuild.h"
#include "UiTask.h"

namespace KysChess::Swarm
{
class Game;
class FrameBudget;

// The offer is previewed on a copy of the build, using the same equip path as selection.
struct GearComparison
{
    Piece current;
    Piece offered;
    int piecesBefore{};
    int piecesAfter{};
    int lostThreshold{};
    Pairing lostPair = Pairing::Count;
    Pairing gainedPair = Pairing::Count;

    bool upgrade() const { return current.gear == offered.gear; }
    bool activates() const { return piecesAfter >= 2 && piecesAfter > piecesBefore; }
};

GearComparison compareGear(const Build& current, const Build& projected, Slot slot);
UiTask<> chooseReward(UiFlow ui, Game& game, FrameBudget& budget);
} // namespace KysChess::Swarm
