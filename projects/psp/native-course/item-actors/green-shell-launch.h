#pragma once

#include "banana-launch.h"

namespace GreenShell {
struct LaunchState {
    Banana::Flight flight;
    float scale;
    uint32_t flags;
    Banana::Vector direction;
    Banana::Vector perpendicular;
    Banana::Vector initialVelocity;
    float horizontalSpeed;
    float modelYaw;
    unsigned bounceLimit;
    unsigned groundContactTicks;
    float modelSpinRate;
};

// Shared straight release at 807B5178.
template <typename Direction, typename GetYaw>
void LaunchStraight(LaunchState& state, Banana::Vector ownerPosition, bool rearward,
                    float forwardSpeed, unsigned bounceLimit, bool groundContact,
                    Direction resolveDirection, GetYaw getYaw)
{
    const auto aim = rearward ? resolveDirection(false, 30.f, 1.f, 40.f)
                              : resolveDirection(true, forwardSpeed, 1.f, 35.f);
    state.direction = aim.direction;
    state.perpendicular = {-aim.direction.z, 0.f, aim.direction.x};
    state.horizontalSpeed = aim.strength;
    state.flight.velocity.x = aim.direction.x * aim.strength;
    state.flight.velocity.z = aim.direction.z * aim.strength;
    if (state.scale < .8f) {
        state.scale = .8f;
        if (!rearward) state.flight.position = ownerPosition;
    }

    state.bounceLimit = bounceLimit;
    state.groundContactTicks = groundContact ? 30 : 0;
    state.modelSpinRate = .08f;
    state.modelYaw = getYaw();
    state.flags |= 0x01000000u;
    state.initialVelocity = state.flight.velocity;
}

// ObjGreenShell::SetInitialPosition (807AEB98) selects the original
// Grand Prix or alternate limits before the shared launch.
template <typename Direction, typename GetYaw>
bool Launch(LaunchState& state, Banana::Vector ownerPosition, bool alternateLimits,
            uint16_t directionFlags, bool groundContact, Direction resolveDirection, GetYaw getYaw)
{
    const bool rearward = (directionFlags & 0x20) != 0;
    const unsigned bounces = rearward ? (alternateLimits ? 3 : 4) : (alternateLimits ? 7 : 9);
    LaunchStraight(state, ownerPosition, rearward, 85.f, bounces, groundContact,
                   resolveDirection, getYaw);
    return !rearward;
}

// ObjShell::UpdateModelRotation increases the spin before advancing the yaw.
inline void AdvanceModelSpin(LaunchState& state)
{
    state.modelSpinRate = std::min(state.modelSpinRate + .003f, .14f);
    state.modelYaw += state.modelSpinRate;
}


// Shared shell flight applies gravity after the course collision path.
inline void AdvanceVerticalFlight(Banana::Flight& flight, uint32_t flags)
{
    const bool limited = (flags & 0x20) != 0;
    auto& vertical = flight.velocity.y;
    if (vertical > 0.f) {
        vertical -= 4.2f;
        if (limited) vertical *= vertical > 100.f ? .125f : .9f;
    } else {
        vertical -= 2.f;
        if (limited) vertical = std::max(vertical, -100.f);
    }
}

}
