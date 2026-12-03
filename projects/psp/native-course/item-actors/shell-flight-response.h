#pragma once

#include "green-shell-launch.h"
#include "red-shell-contact.h"
#include "shell-wall-response.h"

namespace KartItem {

enum class ShellFlightResult { Continue, BounceLimit, BreakOnSurface, BreakOnWall, KartContact };

struct ShellFlightMotion {
    Banana::Flight flight;
    ShellWallMotion wall;
    float speed;
    bool surfaceEffectActive, grounded;
};

// 807B5588 processes the primary sweep flags before any auxiliary query.
template <class FindFloor, class UpdateSurface>
bool ObserveShellPrimaryContact(ShellFlightMotion& shell, const RedShell::RouteContact& contact,
                                int age, FindFloor findFloor, UpdateSurface updateSurface)
{
    if (!contact.hit) return false;
    bool modeRefreshed = false;
    if ((contact.surfaces & RedShell::RouteFloorMask) && findFloor()) {
        if (contact.floorNormal.y < .003000020980834961f || (contact.surfaces & 0x80000u)) {
            if (age > 300 && shell.wall.countBounces && shell.wall.mode <= 0) --shell.wall.bounces;
            shell.wall.mode = 30;
            modeRefreshed = true;
        }
        updateSurface();
    }
    if (contact.surfaces & 0x10000u) shell.surfaceEffectActive = true;
    return modeRefreshed;
}

// The road-direction stage at 807B5A24 uses the selected floor normal.
// A secondary query with a floor can reach this stage without the primary floor bit.
template<class BounceCue>
void ResolveShellFloor(ShellFlightMotion& shell, const RedShell::RouteContact& contact,
                       bool secondaryFloor, BounceCue bounceCue)
{
    using Banana::operator+;
    auto& motion = shell.wall;
    if (motion.horizontalPush) {
        if (contact.push.y > 0.f) shell.flight.position.y += contact.push.y;
    } else {
        shell.flight.position = shell.flight.position + contact.push;
    }
    if (!(contact.surfaces & RedShell::RouteFloorMask) && !secondaryFloor) return;

    const auto floor = contact.floorNormal;
    if (motion.mode > 0 && motion.countBounces && motion.bounces < 0) {
        ReflectShellDirection(motion, {floor.x, 0.f, floor.z}, bounceCue);
        motion.updateFlags |= 0x20u;
    } else {
        const auto incident = motion.mode > 0 ? shell.flight.velocity : motion.direction;
        motion.smoothedDirection = GreenShell::SplitWallDirection(incident, floor).tangent;
        NormalizeShellDirection(motion.smoothedDirection);
        const auto direction = motion.smoothedDirection;
        if (motion.mode <= 0 || direction.x * direction.x + direction.z * direction.z >= .0001f)
            motion.direction = direction;
    }

    motion.lateral = ShellDirectionCross(motion.smoothedDirection, floor);
    if (floor.y >= -.98f) motion.up = floor;
}

// The final stage of 807B54F4 runs after KCL surface state and collision
// orientation have been resolved. The three query flags are passed in their
// original order, corresponding to r29, r28 and r27 at 807B5F74.
inline ShellFlightResult FinishShellFlight(ShellFlightMotion& shell, uint32_t surfaces,
                                           unsigned objectId, int movementAge, float previousY,
                                           float targetSpeed, bool contactFlag,
                                           bool alternateContact, bool secondaryContact)
{
    using Banana::operator*;
    using Banana::operator+;
    const bool floor = (surfaces & RedShell::RouteFloorMask) != 0;
    const bool wall = (surfaces & RedShell::RouteWallMask) != 0;
    if (floor || wall)
        shell.flight.velocity = shell.wall.smoothedDirection * shell.speed;

    if (movementAge > 2 && floor && !wall) {
        float rise = shell.flight.position.y - previousY;
        if (shell.wall.mode > 0) rise = std::min(rise, 50.f);
        shell.flight.velocity.y = std::max(shell.flight.velocity.y, rise);
    }
    if (shell.wall.bounces < 0) return ShellFlightResult::BounceLimit;
    if ((surfaces & 0x20000u) && objectId != 5) return ShellFlightResult::BreakOnSurface;

    if (shell.wall.mode <= 0)
        shell.speed += .01f * (targetSpeed - shell.speed);
    if (contactFlag && !alternateContact && !secondaryContact && shell.wall.mode > 0)
        --shell.wall.mode;

    if (floor && shell.wall.mode > 0) {
        shell.flight.velocity = shell.flight.velocity + shell.wall.up * -2.5f;
    } else {
        GreenShell::AdvanceVerticalFlight(shell.flight, shell.wall.flags);
    }
    return ShellFlightResult::Continue;
}

}
