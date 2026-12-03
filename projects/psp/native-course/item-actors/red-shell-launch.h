#pragma once

#include "banana-flight.h"

#include <cstdint>

namespace RedShell {
constexpr unsigned NoTarget = 12;

struct LaunchState {
    uint32_t flags;
    unsigned steeringMode;
    Banana::Vector initialVelocity;
};

// ObjRedShell::SetInitialPosition (807AA688) delegates the actual direction and
// speed setup to one of the two shell launch functions.
template <typename PreviousRacer, typename LaunchStraight, typename LaunchHoming>
bool Launch(LaunchState& state, uint16_t direction, bool alternateRules,
            bool targetingAvailable, unsigned racer, unsigned playerCount,
            PreviousRacer previousRacer, LaunchStraight launchStraight, LaunchHoming launchHoming)
{
    const bool rearward = (direction & 0x20) != 0;
    if (rearward) {
        state.initialVelocity = launchStraight(false, 50.f);
        state.steeringMode = 1;
        return false;
    }

    if (!alternateRules && targetingAvailable) {
        const auto target = racer < NoTarget && playerCount > 1 ? previousRacer(racer) : NoTarget;
        state.initialVelocity = launchHoming(75.f, 45, target);
        state.steeringMode = 3;
    } else {
        state.initialVelocity = launchStraight(true, 75.f);
        state.steeringMode = 2;
    }
    state.flags |= 0x100u;
    return true;
}
}
