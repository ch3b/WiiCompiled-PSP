#pragma once

#include "red-shell-route.h"
#include "banana-direction.h"

namespace RedShell {
// 807B90F4 commits the upcoming sample when it is closer in the course plane.
[[nodiscard]] inline bool AdvanceShellRoute(const KartItem::RouteData& route, Banana::Vector position,
                                           const RouteStep& upcoming, RouteStep& current)
{
    const auto distanceSquared = [&](Banana::Vector point) {
        const float x = point.x - position.x;
        const float z = point.z - position.z;
        return std::fma(z, z, x * x);
    };
    if (!(distanceSquared(upcoming.position) < distanceSquared(current.position))) return false;
    SetRouteSample(route, upcoming.point, upcoming.forward, current);
    return true;
}

struct ShellSteering {
    Banana::Vector direction, side;
    float turn;
    bool acquired;
};

[[nodiscard]] inline float SteeringDot(Banana::Vector a, Banana::Vector b)
{
    return std::fma(a.x, b.x, a.y * b.y) + a.z * b.z;
}

[[nodiscard]] inline Banana::Vector SteeringSide(Banana::Vector forward, Banana::Vector up)
{
    return {std::fma(forward.y, up.z, -(up.y * forward.z)),
            -std::fma(forward.x, up.z, -(up.x * forward.z)),
            -std::fma(forward.y, up.x, -(up.y * forward.x))};
}

// Steering input and turn schedule in 807B4BBC–807B4CFC.
[[nodiscard]] inline ShellSteering PrepareSteering(Banana::Vector position, Banana::Vector waypoint,
    Banana::Vector forward, Banana::Vector up, Banana::Vector side, bool acquired, int ticks, float rate)
{
    Banana::Vector direction{waypoint.x - position.x, waypoint.y - position.y, waypoint.z - position.z};
    if (SteeringDot(forward, direction) < 0.f) {
        side = SteeringSide(forward, up);
        if (SteeringDot(side, direction) > 0.f) direction = side;
        else direction = {-side.x, -side.y, -side.z};
        acquired = true;
    }
    const float turnScale = acquired ? .15f : .08f;
    return {direction, side, turnScale * (1.f - float(ticks) * rate), acquired};
}

// Direction interpolation in 807DE6E8.
[[nodiscard]] inline Banana::Vector BlendTurn(Banana::Vector direction, Banana::Vector target, float turn)
{
    const float alignment = SteeringDot(direction, target);
    float targetWeight = (1.f + alignment) * turn;
    if (targetWeight > 1.f) targetWeight = 1.f;
    float currentWeight = 1.f - targetWeight;
    const float correction = (1.f - alignment) * (.5f * (targetWeight * currentWeight));
    currentWeight += correction;
    targetWeight += correction;
    return direction * currentWeight + target * targetWeight;
}

[[nodiscard]] inline Banana::Vector NormalizeSteering(Banana::Vector input, Banana::Vector fallback)
{
    const float length = Banana::LaunchLengthSquared(input);
    return length > 0.f ? input * Kinoko::EGG::Mathf::frsqrt(length) : fallback;
}

struct ShellMotion {
    Banana::Vector direction, forward, side, velocity;
};

// 807B660C applies the new horizontal heading, projects onto the road, and preserves vertical velocity.
inline void ApplyTurn(Banana::Vector desired, Banana::Vector up, float speed, ShellMotion& motion)
{
    motion.direction.x = desired.x;
    motion.direction.z = desired.z;
    const auto towardRoad = up * SteeringDot(desired, up);
    const auto down = up * .25f;
    const Banana::Vector projected{desired.x - towardRoad.x - down.x,
                                   desired.y - towardRoad.y - down.y,
                                   desired.z - towardRoad.z - down.z};
    motion.forward = NormalizeSteering(projected, motion.forward);
    motion.side = SteeringSide(desired, up);
    motion.velocity.x = motion.forward.x * speed;
    motion.velocity.z = motion.forward.z * speed;
}

inline void SteerTowardWaypoint(Banana::Vector position, Banana::Vector waypoint, Banana::Vector up,
                                float speed, int setupTicks, float setupRate,
                                bool& acquired, ShellMotion& motion)
{
    const auto steering = PrepareSteering(position, waypoint, motion.forward, up,
                                          motion.side, acquired, setupTicks, setupRate);
    const auto target = NormalizeSteering(steering.direction, steering.direction);
    const auto heading = BlendTurn(motion.direction, target, steering.turn);
    ApplyTurn(heading, up, speed, motion);
    acquired = steering.acquired;
}
}
