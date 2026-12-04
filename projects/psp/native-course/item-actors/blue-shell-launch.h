#pragma once

#include "blue-shell-flight.h"
#include "kart-item-contact.h"
#include "shell-owner.h"
#include "shell-actor.h"

namespace KartItem {

struct BlueShellLaunchState {
    ShellActor shell{};
    BlueShellFlight flight{};
};

// Normal launch at 807AC634 sets up shared route flight (807B4878) with
// 60 units of launch speed and a 20-tick acquisition. The use routine
// supplies the initial position and pose before this callback.
inline void LaunchBlueShell(BlueShellLaunchState& state, Banana::Vector center,
                            const ShellOwner& owner, const RouteData& route,
                            const RedShell::RouteStep& ownerRoute, unsigned target,
                            RedShell::HomingTarget targetRoute, int raceParameter)
{
    constexpr unsigned BlueObject = 5;
    state = {};
    state.shell.objectId = BlueObject;
    state.shell.target = target;
    const auto axes = Banana::BuildTrailBasis(owner.launch.up, owner.launch.forward);
    state.shell.modelRotation = ShellBasisQuaternion(axes.right, axes.up, axes.rear);
    const auto aim = [&](bool forward, float speed, float multiplier, float cap) {
        return ResolveShellDirection(owner.launch, owner.direction, owner.kartMoveUp, owner.stickyRoad,
                                     forward, speed, multiplier, cap);
    };
    GreenShell::LaunchState launch{};
    launch.flight.position = center;
    launch.scale = 1.f;
    launch.flags = 0x02000000u | ContactOwnerProtected;
    GreenShell::LaunchStraight(launch, owner.launch.position, false, 60.f, 0, owner.groundContact, aim,
                               [] { return 0.f; });
    InstallStraightShellLaunch(state.shell, launch, owner.launch.up, false);
    state.shell.homing.Start(route, ownerRoute, targetRoute, raceParameter, {20, true, .00800000038f});
}

}
