#pragma once

#include "red-shell-steering.h"

namespace RedShell {
// 807B5068 guides until a qualified tick takes the countdown to zero. The
// route-following callback runs on the tick after route acquisition.
template <class Guide, class CountsSetupTick, class BeginRouteFollow, class FollowRoute>
void TickHomingPhase(int& setupTicks, Guide guide, CountsSetupTick countsSetupTick,
                     BeginRouteFollow beginRouteFollow, FollowRoute followRoute)
{
    if (setupTicks < 0) {
        followRoute();
        return;
    }
    guide();
    if (!setupTicks) {
        if (beginRouteFollow()) setupTicks = -1;
    } else if (countsSetupTick()) {
        --setupTicks;
    }
}

struct InitialRouteCurve {
    Banana::Vector beforeStart, start, afterStart, end;
};

struct RouteFollowRate {
    float speed, curveDistanceScale, curveRate, curveProgressRate, curveProgress;
};

// Speed and progress of the current authored route segment in 807B4D2C.
[[nodiscard]] inline bool AdvanceRouteFollowRate(RouteFollowRate& state, float targetSpeed,
                                                float speedBlend)
{
    state.speed += speedBlend * (targetSpeed - state.speed);
    state.curveRate = state.speed;
    state.curveProgressRate = state.curveRate * state.curveDistanceScale;
    state.curveProgress += state.curveProgressRate;
    return state.curveProgress >= 1.f;
}

// 807B4944 seeds the initial cubic once the shell is aligned or in its air mode.
[[nodiscard]] inline bool BeginRouteCurve(Banana::Vector position, Banana::Vector waypoint,
                                         Banana::Vector heading, bool airMode, InitialRouteCurve& curve)
{
    constexpr float Alignment = 0x1.bb67aep-1f;
    const Banana::Vector delta{waypoint.x - position.x, waypoint.y - position.y, waypoint.z - position.z};
    const auto aim = NormalizeSteering(delta, {});
    if (!(SteeringDot(heading, aim) > Alignment) && !airMode) return false;
    const auto quarter = delta * .25f;
    const auto tangent = heading * SteeringDot(quarter, heading);
    curve = {{position.x - tangent.x, position.y - tangent.y, position.z - tangent.z},
             position, position + (quarter + tangent), waypoint};
    return true;
}
}
