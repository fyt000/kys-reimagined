#include "BattleFootwork.h"

#include "FighterCalibration.h"
#include "battle/BattleMath.h"
#include "battle/BattleRuntimeState.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace
{
constexpr float tau = 2.f * std::numbers::pi_v<float>;

float ramp(float start, float end, float value)
{
    const float t = std::clamp((value - start) / (end - start), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}

float cycle(float turns)
{
    return turns - std::floor(turns);
}

// A continuous hem across both boots can follow the hips more closely than
// two separate trouser legs. Measure the opaque rows already used for impacts.
float hemCoverage(const KysChess::FighterPose& pose, std::span<const KysChess::FighterRun> runs, int dx, int dy)
{
    const auto pivot = pose.anchor(dx, dy);
    const auto [a, b] = pose.feet;
    const float middle = (a.x + b.x) * .5f + pivot.x;
    const float low = (a.y + b.y) * .5f + pivot.y;
    int solid = 0;
    for (const auto& run : runs)
    {
        const float y = run.y * pose.scale;
        if (y > low - 15 && y <= low + 4 && run.left * pose.scale < middle - 2 && run.right * pose.scale > middle + 2)
            ++solid;
    }
    return ramp(2, 12, float(solid));
}
}

void BattleFootwork::advance(const KysChess::Battle::BattleRuntimeUnitRecord& unit,
    const KysChess::Battle::BattleRuntimeState& runtime)
{
    const auto& motion = unit.motion;
    const auto& stride = unit.stride;
    auto step = motion.position - std::exchange(previous, motion.position);
    step.z = 0;
    const float travel = step.norm();
    const bool heading = stride.direction.norm() > .01f;
    const auto reset = [&] { *this = {.previous = motion.position}; };
    // Only the planner's approach and movement dash establish a stride.
    // Backsteps, action dashes and forced motion use their original poses.
    if (!unit.alive || unit.controlled() || unit.pendingCast || unit.blinkReturn
        || unit.animation.acting() || unit.animation.actType >= 0
        || motion.knockbackFrames || motion.knockbackControlFrames || motion.actionDashFrames
        || motion.postDashRetreatFrames || motion.position.z != 0 || unit.movement.targetId < 0)
        return reset();

    const auto& target = runtime.units.require(unit.movement.targetId);
    if (!target.alive) return reset();
    if (targetId != target.id)
    {
        reset();
        targetId = target.id;
    }
    // Reserving the next movement dash costs one stationary tick. Preserve
    // the planted foot through that pause, but never a partial approach.
    if (heading && stride.pausedFrames == 1 && motion.movementDashFrames && distance >= 0 && travel <= .01f)
        return;
    if (stride.pausedFrames || travel <= .01f || (!heading && stride.displacement.norm() <= .01f))
        return reset();

    const float tile = float(runtime.movement.config.tileWidth);
    const float range = float(KysChess::Battle::battleDistance2d(motion.position, target.motion.position));
    const float closing = std::exchange(previousRange, range) - range;
    const float gap = range - float(unit.reach);
    if (gap <= 0) return reset();
    const bool burst = travel > tile / 3.f;
    if (distance < 0)
    {
        // Opposing micro-adjustments cancel. Near attack range require a
        // full tile of pursuit and enough time to see a step before contact.
        approach += step;
        const float required = gap < tile * .5f ? tile : tile * .5f;
        if (!heading || approach.norm() < required || gap < 5 * closing) return;
    }
    if (distance < 0 || burst != fast)
    {
        fast = burst;
        distance = 0;
        // One push and landing over a rapid dash. Resume the ordinary
        // two-foot cadence as soon as the fighter returns to running speed.
        period = fast ? travel * std::max(4, motion.movementDashFrames) : 3 * tile;
    }
    else distance += travel;
    // The threshold frame still uses the exact guard. A one-tick commitment
    // followed by an interruption must never flash a partial pose.
    weight = ramp(0, tile * .5f, distance) * ramp(-3, 44, gap);
}

void BattleFootworkPose::Leg::solve(Pointf pelvis, Pointf groundShift, float height, float roll, float side)
{
    shift = groundShift - Pointf{0, height};
    lift = height;
    rollSin = std::sin(roll);
    rollCos = std::cos(roll);
    // Approximate a bent two-link leg in the drawing plane. Shortening
    // the hip-to-sole chord advances the knee on its original side.
    const auto rest = sole - hip;
    const float length = rest.norm();
    const auto normal = Pointf{rest.y, -rest.x} * (side / length);
    const float bend = std::clamp(length * .15f, 3.f, 8.f);
    const auto stride = sole + shift - pelvis;
    const float chord = std::max(10.f, stride.norm());
    const auto lateral = Pointf{stride.y, -stride.x} * (side / chord);
    const float flex = std::sqrt(std::max(1.f, bend * bend + .25f * (length * length - chord * chord)));
    flexion = lateral * (bend + std::clamp(flex - bend, -4.f, 6.f) * .65f) - normal * bend;
}

Pointf BattleFootworkPose::Leg::displacement(Pointf point, Pointf torso) const
{
    const float t = (point.y - hip.y) / (sole.y - hip.y);
    const float ankle = ramp(0.f, .95f, t);
    const float knee = 4 * ankle * (1 - ankle);
    // Bound the toe roll so a long weapon beside a boot gets no extra leverage.
    const float x = std::clamp(point.x - sole.x, -12.f, 12.f);
    const float y = std::clamp(point.y - sole.y, -12.f, 12.f);
    const auto shoe = shift + Pointf{x * (rollCos - 1) - y * rollSin, y * (rollCos - 1) + x * rollSin};
    return torso * (1 - ankle) + shoe * ankle + flexion * knee;
}

Pointf BattleFootworkPose::upper(Pointf point) const
{
    // Keep the head, neck, weapon and shoulders in one rigid guard pose.
    constexpr float hipY = -49;
    const float y = point.y - hipY;
    return {point.x * cosine - y * sine + offset.x, y * cosine + point.x * sine + hipY + offset.y};
}

Pointf BattleFootworkPose::transform(Pointf point) const
{
    const auto body = upper(point);
    if (!articulation || point.y <= std::min(legs[0].hip.y, legs[1].hip.y)) return body;
    const auto torso = body - point;
    const float width = legs[1].sole.x - legs[0].sole.x;
    const float t = std::clamp((point.x - legs[0].sole.x) / width, 0.f, 1.f);
    const float blend = std::lerp(t, ramp(0, 1, t), .24f);
    const auto lower = legs[0].displacement(point, torso) * (1 - blend) + legs[1].displacement(point, torso) * blend;
    // Parts of long weapons outside the stance stay with the hands. Limit
    // the lever arm of the lean on the outer edges of the leg mesh.
    const float beyond = std::abs(point.x - (legs[0].sole.x + width * t));
    return body + (lower - torso) * (articulation * (1 - ramp(7, 57, beyond)));
}

float BattleFootworkPose::lift(int foot) const
{
    return articulation ? legs[foot].lift * articulation : rise;
}

SDL_FPoint BattleFootworkPose::ground(int foot) const
{
    const auto p = transform(legs[foot].sole);
    return {p.x, p.y + lift(foot)};
}

BattleFootworkPose BattleFootworkPose::sample(const BattleFootwork& motion, Pointf direction, bool facesRight,
    const KysChess::FighterPose& pose, std::span<const KysChess::FighterRun> runs, int dx, int dy)
{
    BattleFootworkPose result;
    result.direction = direction;
    for (int i = 0; i < pose.footCount; ++i)
        result.legs[i].sole = {pose.feet[i].x, pose.feet[i].y};
    const float phase = cycle(motion.distance / motion.period);
    const float angle = tau * phase;
    const float weight = motion.weight;
    const float width = std::abs(pose.feet[1].x - pose.feet[0].x);
    const auto lean = [&](float tilt, float surge, float lift) {
        result.sine = std::sin(tilt * direction.x * weight);
        result.cosine = std::cos(tilt * direction.x * weight);
        result.rise = lift * weight;
        result.offset = direction * (surge * weight) - Pointf{0, result.rise};
    };
    if (motion.fast || pose.footCount != 2 || width < 12)
    {
        // A narrow stance can skim in guard without pulling the drawing
        // apart. Only a true burst leaves a pair of fading echoes.
        const float t = std::clamp((phase - .085f) / .83f, 0.f, 1.f);
        const float flight = std::sin(t * std::numbers::pi_v<float>);
        const float skim = flight * flight;
        lean(.05f + .082f * skim, 1.4f + 3.2f * skim - 11.7f * std::sin(angle), 7.2f * skim - 1.34f);
        if (motion.fast) result.echo = std::max(0.f, skim - .22f) * .32f * weight;
        return result;
    }

    const float hem = hemCoverage(pose, runs, dx, dy);
    // In steep Paper views the projected step may run almost vertically.
    // Keep room for the knee and heel to separate in the shorter leg.
    float height = 50;
    for (auto& leg : result.legs)
    {
        // A foreshortened rear leg can start much higher on the canvas.
        // Spread its bend over at least 40 units instead of pinching the hem.
        const float hip = std::min(-50.f + leg.sole.y * .34f, leg.sole.y - 40.f);
        leg.hip = {leg.sole.x * .23f, hip};
        height = std::min(height, leg.sole.y - hip);
    }
    const float travel = std::min({motion.period * .084f,
        width * (.13f - .025f * hem) / std::max(.7f, std::abs(direction.x)),
        .126f * height / std::max(.5f, std::abs(direction.y))});
    // Carry the torso forward steadily. Let the boots absorb most of the
    // motion at contact instead of braking the entire body on each step.
    const float swing = std::sin(angle);
    const float support = std::cos(angle);
    const float transfer = -motion.period * .025f * std::sin(2 * angle);
    lean(.089f + .012f * swing, transfer * .45f + 1.4f, 1.25f * std::cos(2 * angle - .32f));
    // Draw the trailing boot in under the hips instead of stretching the
    // stance equally in both directions. Ease the reach near each landing.
    const float reach = travel * (swing * (1 + .32f * support * support) - .45f);
    const float side = facesRight ? 1.f : -1.f;
    const float middle = (pose.feet[0].x + pose.feet[1].x) * .5f;
    for (auto& leg : result.legs)
    {
        const bool lead = (leg.sole.x - middle) * side > 0;
        const float sign = lead ? 1.f : -1.f;
        // Only the passing foot lifts. The squared curve lands with zero
        // vertical velocity before the other foot starts to rise.
        const float passing = std::max(0.f, sign * support);
        const float lift = passing * passing * (lead ? 6.4f : 5.4f);
        const float roll = -.29f * side * sign * swing * passing * passing;
        const float advance = transfer + sign * reach;
        leg.solve(result.upper(leg.hip), direction * (advance * weight), lift * weight, roll * weight, side);
    }
    result.articulation = .69f + .31f * ramp(12, 25, width);
    return result;
}
