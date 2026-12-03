#pragma once

#include "shell-holder.h"
#include "kart-item-contact.h"
#include "shell-owner.h"
#include "../race-log.h"

namespace KartItem {

inline void LaunchHeldShell(ShellActor& actor, const ShellTether& tether, const ShellOwner& owner,
                            unsigned racer, const RouteData& route, const RedShell::RouteStep& ownerRoute,
                            std::span<const unsigned> places, auto readTarget)
{
    const auto& trail = tether.motion.trail;
    const auto aim = [&](bool ahead, float speed, float multiplier, float cap) {
        return ResolveShellDirection(owner.launch, owner.direction, owner.kartMoveUp,
                                     owner.stickyRoad, ahead, speed, multiplier, cap);
    };
    actor.modelRotation = ShellBasisQuaternion(trail.basis.right, trail.basis.up, trail.basis.rear);
    const auto yaw = [&] {
        const auto ownerUp = owner.launch.up;
        const auto ownerForward = owner.launch.forward;
        const auto ownerRotation = ShellBasisQuaternion(owner.direction.lateral, ownerUp, ownerForward);
        return ShellModelYaw(ownerRotation, actor.modelRotation);
    };
    constexpr uint32_t initialFlags = 0x02000000u | ContactOwnerProtected;
    constexpr float initialScale = 1.f;
    if (actor.objectId == 0) {
        ReleaseGreenShell(actor, trail.center, owner.launch.position, owner.launch.up, initialScale,
                         initialFlags, tether.directionFlags, false, owner.groundContact, aim, yaw);
    } else {
        const auto previousRacer = [&](unsigned ownerIndex) {
            if (places[ownerIndex] <= 1) return RedShell::NoTarget;
            const auto it = std::find(places.begin(), places.end(), places[ownerIndex] - 1);
            return it == places.end() ? RedShell::NoTarget : unsigned(it - places.begin());
        };
        const auto initialize = [&](bool forward, float speed) {
            GreenShell::LaunchState launch{};
            launch.flight.position = trail.center;
            launch.scale = initialScale;
            launch.flags = initialFlags;
            GreenShell::LaunchStraight(launch, owner.launch.position, !forward, speed, 0,
                                       owner.groundContact, aim, yaw);
            return launch;
        };
        const bool forward = ReleaseRedShell(actor, tether.directionFlags, false, racer,
            places.size(), route, ownerRoute, 0, owner.launch.up, previousRacer, initialize, readTarget);
        if (!forward) actor.movement.wall.flags &= ~0x02000000u;
    }
}


template <class StepStraight>
ShellFlightResult UpdateShellRoute(ShellActor& actor, const RouteData& route,
                                   RedShell::HomingTarget target, float radius,
                                   float targetSpeed, StepStraight stepStraight)
{
    auto& shell = actor.movement;
    auto& wall = shell.wall;
    RedShell::RouteCollisionMotion collision{shell.flight.position, shell.flight.position,
        shell.flight.velocity, wall.up, wall.horizontalPush, wall.mode > 0,
        shell.surfaceEffectActive, (wall.flags & 0x20u) != 0, actor.steeringMode};
    RedShell::ShellMotion motion{wall.direction, wall.smoothedDirection, wall.lateral, shell.flight.velocity};
    auto result = ShellFlightResult::Continue;
    actor.homing.Tick(route, target, 0, collision, motion, shell.speed, radius, 0,
        [&] {
            result = stepStraight();
            collision.position = shell.flight.position;
            collision.velocity = shell.flight.velocity;
            collision.up = wall.up;
            motion = {wall.direction, wall.smoothedDirection, wall.lateral, shell.flight.velocity};
        },
        [&] { return shell.grounded && result == ShellFlightResult::Continue; },
        [] {},
        [&] { result = ShellFlightResult::BreakOnWall; },
        [&] { result = ShellFlightResult::BreakOnSurface; }, targetSpeed);
    shell.flight = {collision.position, collision.velocity};
    wall.direction = motion.direction;
    wall.smoothedDirection = motion.forward;
    wall.lateral = motion.side;
    wall.up = collision.up;
    shell.surfaceEffectActive = collision.effectActive;
    return result;
}

template <class Bounce>
inline ShellFlightResult UpdateShellActor(ShellActor& actor, const RouteData& route,
                                          RedShell::HomingTarget target, unsigned raceMs, Bounce onBounce)
{
    auto& wall = actor.movement.wall;
    if (wall.updateFlags & 2u) return ShellFlightResult::KartContact;
    wall.flags = UpdateContactOwnerProtection(wall.flags, int(actor.age + 1));
    const float radius = PspItemSource::ObjectShapes[actor.objectId].courseRadius;
    const auto bounce = [&] {
        onBounce();
        RaceLog("item-shell-bounce object=%u race_ms=%u\n", actor.objectId, raceMs);
    };
    const auto refreshSurface = [](const Kinoko::Field::CollisionDirector::CollisionEntry&) {};
    if (actor.objectId == 0)
        return StepGreenShell(actor, radius, 0, false, refreshSurface, bounce);
    return StepRedShell(actor, radius, 0, false, refreshSurface, bounce, [&](auto& red, auto stepStraight) {
        return UpdateShellRoute(red, route, target, radius, 130.f, stepStraight);
    });
}

}
