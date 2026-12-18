#include "BattleMovementPhysics.h"

#include "BattleMath.h"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace KysChess::Battle
{

namespace
{

constexpr double AirborneTerrainClearanceTileFactor = 3.0;

bool segmentWalkable(const BattleMovementState& world, Pointf from, Pointf to)
{
    const double tileWidth = world.config.tileWidth;
    if (std::min(from.z, to.z) >= tileWidth * AirborneTerrainClearanceTileFactor) return true;
    const int steps = std::max(1, battleTravelFrames2d(from, to, std::max(1.0, tileWidth / 4.0)));
    for (int step = 1; step <= steps; ++step)
    {
        const auto probe = from + (to - from) * (static_cast<double>(step) / steps);
        const auto cell = battleIsometricGridPosition(probe, world.terrain.coordCount, tileWidth);
        if (!world.terrain.isWalkable(cell.x, cell.y)) return false;
    }
    return true;
}

}  // namespace

void advanceMovementPhysics(BattleMovementPhysicsState& state, const BattleMovementState& world,
    int unitId, std::span<const BattleMovementUnit> obstacles)
{
    const auto& config = world.config;
    assert(config.tileWidth > 0 && world.terrain.coordCount > 0);
    assert(state.knockbackFrames == 0 || state.movementDashFrames == 0);
    const bool movementDashActive = state.movementDashFrames > 0;
    const bool movementDashEnding = state.movementDashFrames == 1;
    const bool actionDashActive = state.actionDashFrames > 0;
    const bool postDashRetreatActive = state.postDashRetreatFrames > 0;
    const bool knockbackActive = state.knockbackFrames > 0;
    if (state.actionDashFrames > 0 && !knockbackActive && !movementDashActive)
    {
        state.velocity = state.actionDashVelocity;
    }
    else if (postDashRetreatActive && !knockbackActive && !actionDashActive && !movementDashActive)
    {
        state.velocity = state.postDashRetreatVelocity;
    }
    const double separation = actionDashActive || movementDashActive || postDashRetreatActive || knockbackActive
        ? 1.0 : config.bodyRadius;
    const auto canMove = [&](Pointf next)
    {
        // A dash may cross a body on the way to the reserved landing.
        if (state.position.z <= 1.0f && state.movementDashFrames <= 1)
        {
            for (const auto& other : obstacles)
            {
                if (other.id == unitId) continue;
                const double distance = battleDistance2d(next, other.motion.position);
                if (distance < separation && distance <= battleDistance2d(state.position, other.motion.position))
                    return false;
            }
        }
        return segmentWalkable(world, state.position, next);
    };
    const auto velocity = state.velocity;
    const double velocityNorm = velocity.norm();
    const double stepDistance = knockbackActive
        ? std::max(1.0, config.tileWidth / 4.0)
        : std::max(velocityNorm, 1.0);
    const int stepCount = knockbackActive
        ? std::max(1, battleTravelFrames3d({}, velocity, stepDistance))
        : 1;
    Pointf appliedVelocity;
    bool blocked = false;
    for (int step = 1; step <= stepCount; ++step)
    {
        auto nextPosition = state.position + velocity * (1.0 / stepCount);
        if (canMove(nextPosition))
        {
            appliedVelocity += nextPosition - state.position;
            state.position = nextPosition;
            continue;
        }

        bool canSlide = false;
        auto xOnly = state.position;
        xOnly.x = nextPosition.x;
        if (!knockbackActive && canMove(xOnly))
        {
            appliedVelocity += xOnly - state.position;
            state.position = xOnly;
            state.velocity.y = 0;
            canSlide = true;
        }
        auto yOnly = state.position;
        yOnly.y = nextPosition.y;
        if (!knockbackActive && !canSlide && canMove(yOnly))
        {
            appliedVelocity += yOnly - state.position;
            state.position = yOnly;
            state.velocity.x = 0;
            canSlide = true;
        }

        if (!canSlide)
        {
            blocked = true;
            break;
        }
    }
    if (blocked)
    {
        state.velocity = { 0, 0, 0 };
        state.movementDashFrames = 0;
        state.actionDashFrames = 0;
        state.actionDashVelocity = {};
        state.postDashRetreatFrames = 0;
        state.knockbackFrames = 0;
        state.knockbackControlFrames = 0;
    }
    else if (knockbackActive)
    {
        state.velocity = appliedVelocity;
    }

    if (state.knockbackFrames > 0)
    {
        --state.knockbackFrames;
    }
    if (state.knockbackControlFrames > 0)
    {
        --state.knockbackControlFrames;
    }

    if (state.actionDashFrames > 0)
    {
        --state.actionDashFrames;
        if (state.actionDashFrames == 0)
        {
            state.actionDashVelocity = {};
            if (!knockbackActive && !movementDashActive && state.postDashRetreatFrames <= 1)
            {
                state.velocity = { 0, 0, 0 };
            }
        }
    }
    if (state.movementDashFrames > 0)
    {
        --state.movementDashFrames;
    }
    if (!movementDashActive && state.postDashRetreatFrames > 0)
    {
        --state.postDashRetreatFrames;
    }
    if (movementDashEnding)
    {
        state.movementDashSpreadFrames = config.postDashSpreadFrames;
    }
    else if (!movementDashActive && state.movementDashSpreadFrames > 0)
    {
        --state.movementDashSpreadFrames;
    }
    if (state.movementDashCooldown > 0)
    {
        --state.movementDashCooldown;
    }
    if (state.position.z < 0)
    {
        state.position.z = 0;
    }
    if (state.position.z == 0 && state.velocity.norm() != 0 && state.movementDashFrames == 0)
    {
        auto friction = -state.velocity;
        friction.normTo(config.friction);
        state.acceleration = { friction.x, friction.y, config.gravity };
    }
    else
    {
        state.acceleration = { 0, 0, config.gravity };
    }
    state.velocity += state.acceleration;
    if (state.position.z == 0)
    {
        state.velocity.z = 0;
    }
    if (state.velocity.norm() < 0.1)
    {
        state.velocity.x = 0;
        state.velocity.y = 0;
    }
}

double deathKickSpeed(int committedHpDamage)
{
    constexpr double MaxDeathKickSpeed = 75.0;

    return std::clamp(committedHpDamage / 3.0 + 5.0, 0.0, MaxDeathKickSpeed);
}

Pointf deathKickVelocity(Pointf direction, int committedHpDamage)
{
    const double speed = deathKickSpeed(committedHpDamage);
    const double verticalSpeed = std::min(6.0, speed * 0.35);
    const double horizontalSpeed = std::sqrt(std::max(0.0, speed * speed - verticalSpeed * verticalSpeed));

    direction.z = 0.0f;
    if (direction.norm() <= 0.01)
    {
        direction = { 1, 0, 0 };
    }
    direction.normTo(static_cast<float>(horizontalSpeed));
    direction.z = static_cast<float>(verticalSpeed);
    return direction;
}

bool needsCorpsePhysics(const BattleUnitMotion& motion)
{
    return motion.position.z > 0.0f || motion.velocity.norm() > 0.01;
}

}  // namespace KysChess::Battle
