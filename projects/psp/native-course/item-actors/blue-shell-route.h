#pragma once

#include "blue-shell-launch.h"
#include "shell-race.h"

namespace KartItem {

struct BlueShellAcquireTarget {
    Banana::Vector position{};
    unsigned racer = RedShell::NoTarget;
    uint8_t point = RouteData::PointLinks::NoPoint;
    bool blocked = true;
};

// 807B45B0 distinguishes the target that already shares the route point
// from other candidates; close targets can be acquired without the angle test.
inline bool CanAcquireBlueShellTarget(const BlueShellAcquireTarget& target,
                                      Banana::Vector center, Banana::Vector routeCenter,
                                      uint8_t itemPoint, unsigned& samePointTarget)
{
    if (target.blocked) return false;
    if (samePointTarget != target.racer)
        samePointTarget = target.point == itemPoint ? target.racer : RedShell::NoTarget;
    const auto delta = target.position + center * -1.f;
    const float horizontal = delta.x * delta.x + delta.z * delta.z;
    if ((horizontal >= 5000.f * 5000.f || delta.y > 1000.f || delta.y < -1500.f) &&
        samePointTarget != target.racer)
        return false;
    const float distance = horizontal + delta.y * delta.y;
    if (distance < 1000.f * 1000.f) return true;
    const auto routeOffset = routeCenter + center * -1.f;
    const float dot = RedShell::SteeringDot(delta, routeOffset);
    return dot > 0.f;
}

// 807AD5EC advances the shared 807B5068 route phase. The caller handles
// target selection and the transition to the separate home/dive actor phases.
inline ShellFlightResult AdvanceBlueShellRoute(BlueShellLaunchState& state, const RouteData& route,
                                               RedShell::HomingTarget target)
{
    auto& actor = state.shell;
    auto& movement = actor.movement;
    auto& wall = movement.wall;
    wall.flags = UpdateContactOwnerProtection(wall.flags, int(++actor.age));
    constexpr float radius = PspItemSource::ObjectShapes[5].courseRadius;
    constexpr float routeSpeed = 130.f;
    const auto stepStraight = [&] {
        return StepShellCourse(movement, radius, 0, actor.objectId, int(actor.age), 105.f, false,
            [](const Kinoko::Field::CollisionDirector::CollisionEntry&) {}, [] {});
    };
    const auto result = UpdateShellRoute(actor, route, target, radius, routeSpeed, stepStraight);
    StepShellModel(actor);
    return result;
}

}
