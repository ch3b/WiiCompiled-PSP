#pragma once

#include "banana-flight.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Banana {
struct LaunchOwner {
    Vector position;
    Vector up;
    Vector forward;
    Vector motionDelta;
    float speed;
    float cappedSpeedRatio;
    float launchSpeedBonus;
};

struct LaunchDirection {
    Vector direction;
    float strength;
};

struct Launch {
    Flight flight;
    float scale;
    uint32_t flags;
    float releaseMode = 0.f;
};

// ObjThrowable::SetInitialPositionImpl chooses the initial speed passed to the
// rear-facing direction helper. Keep the paired-single dot-product order.
inline float RearDirectionSpeed(Vector forward, Vector motionDelta)
{
    const float projected = std::fma(motionDelta.x, forward.x, motionDelta.y * forward.y) +
                            motionDelta.z * forward.z;
    return std::max(.15f * projected, 14.f);
}

struct ThrowableParameters {
    float speed, lift, rearLift;
    unsigned mode = 0;
};

// ObjThrowable::SetInitialPositionImpl (807B7104).
// ObjBanana::SetInitialPosition supplies 85, 40, 10 to this path.
// resolveDirection binds the two PlayerObj direction helpers. sampleNoise binds
// Raceinfo's RNG and is called in Z, X order when owner speed is below 30.
template <typename DirectionResolver, typename SampleNoise>
bool SetThrowableLaunch(Launch& launch, const LaunchOwner& owner, bool forwardThrow,
                      DirectionResolver resolveDirection, SampleNoise sampleNoise,
                      ThrowableParameters parameters)
{
    auto launchDirection = forwardThrow ? resolveDirection(true, parameters.speed, 1.7f, 70.f)
        : resolveDirection(false, RearDirectionSpeed(owner.forward, owner.motionDelta), 1.f, 70.f);
    launchDirection.strength += (1.f - owner.cappedSpeedRatio) * 3.f;
    if (forwardThrow && owner.launchSpeedBonus > 0.f) {
        launchDirection.strength += 1.3f * owner.launchSpeedBonus;
    }
    if (owner.speed < 30.f) {
        launchDirection.direction.z += sampleNoise(.06f) - .03f;
        launchDirection.direction.x += sampleNoise(.06f) - .03f;
    }

    const float verticalMotion = owner.motionDelta.y;
    float lift = parameters.rearLift + verticalMotion * (verticalMotion > 0.f ? .4f : 1.2f);
    if (forwardThrow) {
        lift = parameters.lift + .125f * owner.speed;
        lift += std::clamp(verticalMotion * (verticalMotion > 0.f ? 2.f : .5f), -20.f, 20.f);
    }
    const auto axis = launchDirection.direction;
    const float strength = launchDirection.strength;
    launch.flight.velocity = {axis.x * strength + owner.up.x * lift,
                              axis.y * strength + owner.up.y * lift,
                              axis.z * strength + owner.up.z * lift};
    if (forwardThrow) {
        launch.flight.position = owner.position;
    } else if (owner.launchSpeedBonus > 0.f && owner.speed < 20.f && launch.scale < .8f) {
        launch.flight.position.x += (owner.up.x - owner.forward.x) * 20.f;
        launch.flight.position.y += (owner.up.y - owner.forward.y) * 20.f;
        launch.flight.position.z += (owner.up.z - owner.forward.z) * 20.f;
    }
    launch.scale = std::max(.8f, launch.scale);
    launch.flags &= ~0x3800u;
    launch.releaseMode = float(parameters.mode);
    return forwardThrow;
}
template <typename DirectionResolver, typename SampleNoise>
bool SetInitialLaunch(Launch& launch, const LaunchOwner& owner, bool forwardThrow,
                      DirectionResolver resolveDirection, SampleNoise sampleNoise)
{
    launch.flags |= 0x04040000u;
    return SetThrowableLaunch(launch, owner, forwardThrow, resolveDirection, sampleNoise,
                              {85.f, 40.f, 10.f});
}

}
