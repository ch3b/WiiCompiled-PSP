#pragma once

#include "red-shell-kcl.h"
#include "shell-flight-response.h"

namespace KartItem {

struct ShellPrimarySweep {
    Banana::Vector previousPosition;
    RedShell::RouteContact contact;
    bool modeRefreshed;
    bool secondaryFloor;
};

// The wall-only retry at 807B565C feeds a single synthetic contribution
// back to the primary bounds. A nearly inverted wall stays a wall.
inline bool MergeShellSecondaryContact(ShellFlightMotion& shell, RedShell::RouteContact& primary,
                                       const RedShell::RouteContact& secondary)
{
    using Banana::operator+;
    using Banana::operator*;
    if (!secondary.hit) return false;

    const auto correction = secondary.push;
    const float depth = Kinoko::EGG::Mathf::sqrt(Banana::LaunchLengthSquared(correction));
    const auto normal = depth > 0.f ? correction * (1.f / depth) : correction;
    primary.hit = true;
    primary.minimum = {std::min(primary.minimum.x, correction.x),
                       std::min(primary.minimum.y, correction.y),
                       std::min(primary.minimum.z, correction.z)};
    primary.maximum = {std::max(primary.maximum.x, correction.x),
                       std::max(primary.maximum.y, correction.y),
                       std::max(primary.maximum.z, correction.z)};
    primary.push = primary.minimum + primary.maximum;

    if (secondary.wallNormal.y >= -.98f) {
        if (depth > primary.floorDepth) {
            primary.floorDepth = depth;
            primary.floorNormal = normal;
        }
        return true;
    }

    if (shell.wall.smoothedDirection.y > 0.f)
        shell.wall.smoothedDirection.y = -shell.wall.smoothedDirection.y;
    shell.wall.flags &= ~0x20000u;
    if (shell.wall.countBounces) {
        shell.wall.updateFlags |= 0x20u;
        --shell.wall.bounces;
    }
    if (primary.wallDepth > -std::numeric_limits<float>::min()) {
        primary.perpendicularity = std::clamp(1.f - RedShell::SteeringDot(primary.wallNormal, normal),
                                              primary.perpendicularity, 1.f);
    }
    if (depth > primary.wallDepth) {
        primary.wallDepth = depth;
        primary.wallNormal = normal;
    }
    return false;
}

// The opening 807B54F4 stage integrates position and queries the course
// using the object's radius and its own collision time offset.
template <class UpdateSurface>
ShellPrimarySweep BeginShellCourseStep(ShellFlightMotion& shell, float radius, unsigned timeOffset,
                                       int age, UpdateSurface updateSurface)
{
    using Banana::operator+;
    using namespace Kinoko::Field;
    const auto previous = shell.flight.position;
    shell.flight.position = previous + shell.flight.velocity;
    auto contact = RedShell::SweepRouteContact(previous, shell.flight.position, radius,
                                                     timeOffset, shell.wall.horizontalPush);
    const CollisionDirector::CollisionEntry* entry = nullptr;
    auto* director = CollisionDirector::Instance();
    const auto observe = [&] {
        entry = director->findClosestCollisionEntry(KCLTypeMask(RedShell::RouteFloorMask));
        return entry != nullptr;
    };
    const bool refreshed = ObserveShellPrimaryContact(shell, contact, age, observe,
                                                      [&] { updateSurface(*entry); });
    bool secondaryFloor = false;
    if (shell.wall.mode > 0) {
        const auto secondary = RedShell::SweepCourseMask(previous, shell.flight.position, radius,
                                                         timeOffset, RedShell::RouteWallMask);
        secondaryFloor = MergeShellSecondaryContact(shell, contact, secondary);
    }
    return {previous, contact, refreshed, secondaryFloor};
}


template <class UpdateSurface, class BounceCue>
ShellFlightResult StepShellCourse(ShellFlightMotion& shell, float radius, unsigned timeOffset,
                                  unsigned objectId, int age, float targetSpeed,
                                  bool expireOnBounce, UpdateSurface updateSurface,
                                  BounceCue bounceCue)
{
    const auto sweep = BeginShellCourseStep(shell, radius, timeOffset, age, updateSurface);
    const auto& contact = sweep.contact;
    shell.grounded = (contact.surfaces & RedShell::RouteFloorMask) || sweep.secondaryFloor;
    if (contact.hit) {
        ResolveShellFloor(shell, contact, sweep.secondaryFloor, bounceCue);
        if (contact.surfaces & RedShell::RouteWallMask) {
            shell.wall.position = shell.flight.position;
            const auto result = ResolveShellWall(shell.wall, contact.wallNormal, contact.push,
                                                 expireOnBounce, bounceCue);
            shell.flight.position = shell.wall.position;
            if (result == ShellWallResult::Break) return ShellFlightResult::BreakOnWall;
        }
    }
    return FinishShellFlight(shell, contact.surfaces, objectId, age, sweep.previousPosition.y,
                             targetSpeed, contact.hit, sweep.modeRefreshed, sweep.secondaryFloor);
}

}
