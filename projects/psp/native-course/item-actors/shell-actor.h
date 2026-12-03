#pragma once

#include "red-shell-actor.h"
#include "red-shell-launch.h"
#include "shell-course-step.h"

#include <egg/math/Quat.hh>

namespace KartItem {

struct ShellActor {
    unsigned objectId;
    unsigned age = 0;
    unsigned steeringMode = 0;
    unsigned target = RedShell::NoTarget;
    ShellFlightMotion movement{};
    GreenShell::LaunchState launch{};
    RedShell::HomingActor homing{};
    Kinoko::EGG::Quatf modelRotation = Kinoko::EGG::Quatf::ident;
};

// ObjKoura model spin uses the contact up vector and 807B9C70's
// half-angle orientation, then normalized 0.1 quaternion interpolation.
inline void StepShellModel(ShellActor& shell)
{
    using namespace Kinoko::EGG;
    GreenShell::AdvanceModelSpin(shell.launch);
    const auto up = shell.movement.wall.up;
    if (!(up.y > -.98f)) return;
    const float root = Mathf::sqrt(2.f * (1.f + up.y));
    const float x = up.z / root;
    const float z = -up.x / root;
    const auto [sine, cosine] = Mathf::SinCosFIdx(40.7436637878418f * (shell.launch.modelYaw * .5f));
    const Quatf desired{.5f * root * cosine, x * cosine - z * sine,
                       .5f * root * sine, x * sine + z * cosine};
    auto& model = shell.modelRotation;
    const auto blend = [](float previous, float target) {
        return previous + .1f * (target - previous);
    };
    model = {blend(model.w, desired.w), blend(model.v.x, desired.v.x),
             blend(model.v.y, desired.v.y), blend(model.v.z, desired.v.z)};
    const float normSquared = model.squaredNorm();
    if (normSquared > 0.f) model *= Mathf::frsqrt(normSquared);
}

// The shell-specific vtable launch passes its controller results into the
// shared ObjKoura flight fields. Green and Red both use 807B5178.
inline void InstallStraightShellLaunch(ShellActor& actor, const GreenShell::LaunchState& launch,
                                        Banana::Vector up, bool countBounces)
{
    actor.launch = launch;
    auto& shell = actor.movement;
    shell.flight = launch.flight;
    shell.speed = launch.horizontalSpeed;
    shell.wall.position = launch.flight.position;
    shell.wall.direction = shell.wall.smoothedDirection = launch.direction;
    shell.wall.up = up;
    shell.wall.lateral = launch.perpendicular;
    shell.wall.flags = launch.flags;
    shell.wall.mode = int(launch.groundContactTicks);
    shell.wall.bounces = countBounces ? int(launch.bounceLimit) : 0;
    shell.wall.countBounces = countBounces;
    shell.wall.reflectOnWall = true;
}

template <class ResolveDirection, class ReadYaw>
void ReleaseGreenShell(ShellActor& actor, Banana::Vector tetheredCenter, Banana::Vector ownerPosition,
                       Banana::Vector up, float scale, uint32_t flags, uint16_t stick, bool alternateRules,
                       bool groundContact, ResolveDirection resolveDirection, ReadYaw readYaw)
{
    GreenShell::LaunchState launch{};
    launch.flight.position = tetheredCenter;
    launch.scale = scale;
    launch.flags = flags;
    const bool forward = GreenShell::Launch(launch, ownerPosition, alternateRules, stick,
                                            groundContact, resolveDirection, readYaw);
    actor.steeringMode = forward ? 2 : 1;
    InstallStraightShellLaunch(actor, launch, up, true);
}

// 807AA688 chooses red straight or homing launch before installing the same
// movement state. initializeStraight owns the shared PSP owner-direction binding.
template <class PreviousRacer, class InitializeStraight, class ReadTarget>
bool ReleaseRedShell(ShellActor& actor, uint16_t stick, bool alternateRules, unsigned racer,
                     unsigned playerCount, const RouteData& route, const RedShell::RouteStep& ownerRoute,
                     int raceParameter, Banana::Vector up, PreviousRacer previousRacer,
                     InitializeStraight initializeStraight, ReadTarget readTarget)
{
    const bool targetingAvailable = ownerRoute.point != RouteData::PointLinks::NoPoint;
    RedShell::LaunchState selection{};
    const auto startStraight = [&](bool forward, float speed, bool countBounces) {
        const auto launch = initializeStraight(forward, speed);
        InstallStraightShellLaunch(actor, launch, up, countBounces);
        return launch.flight.velocity;
    };
    const bool forward = RedShell::Launch(selection, stick, alternateRules, targetingAvailable, racer,
        playerCount, previousRacer,
        [&](bool ahead, float speed) { return startStraight(ahead, speed, true); },
        [&](float speed, int, unsigned target) {
            actor.target = target;
            const auto velocity = startStraight(true, speed, true);
            actor.homing.Start(route, ownerRoute, readTarget(target), raceParameter);
            return velocity;
        });
    actor.launch.initialVelocity = selection.initialVelocity;
    actor.movement.wall.flags |= selection.flags;
    actor.steeringMode = selection.steeringMode;
    return forward;
}

template <class UpdateSurface, class BounceCue>
ShellFlightResult StepGreenShell(ShellActor& actor, float radius, unsigned timeOffset,
                                bool expireOnBounce, UpdateSurface updateSurface, BounceCue bounceCue)
{
    if (++actor.age == 900) actor.movement.wall.bounces = 0;
    if (actor.age == 1500) return ShellFlightResult::BounceLimit;
    const auto result = StepShellCourse(actor.movement, radius, timeOffset, actor.objectId,
                                       int(actor.age), 105.f, expireOnBounce, updateSurface, bounceCue);
    StepShellModel(actor);
    return result;
}


template <class UpdateSurface, class BounceCue, class StepHoming>
ShellFlightResult StepRedShell(ShellActor& actor, float radius, unsigned timeOffset,
                              bool expireOnBounce, UpdateSurface updateSurface,
                              BounceCue bounceCue, StepHoming stepHoming)
{
    if (++actor.age == 2400) return ShellFlightResult::BounceLimit;
    const auto stepStraight = [&] {
        return StepShellCourse(actor.movement, radius, timeOffset, actor.objectId, int(actor.age),
                               105.f, expireOnBounce, updateSurface, bounceCue);
    };
    const auto result = actor.steeringMode == 3 ? stepHoming(actor, stepStraight) : stepStraight();
    StepShellModel(actor);
    return result;
}

}
