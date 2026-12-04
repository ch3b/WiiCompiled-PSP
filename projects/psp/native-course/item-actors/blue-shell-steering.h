#pragma once

#include "trail-motion.h"

namespace KartItem {

struct BlueShellSteeringFrame {
    Banana::Vector center, velocity, targetCenter, targetDirection, targetUp;
    bool steerAroundBack;
};

struct BlueShellSteeringSample {
    Banana::Vector offset, followVelocity, position;
};

// ObjKouraTogezo uses 807B3FDC to predict the target point, apply the
// pursuit displacement limit, then interpolate the movement vector.
inline BlueShellSteeringSample StepBlueShellSteering(const BlueShellSteeringFrame& frame,
    float speedLimit, float orbitRadius, float response, float velocityBlend, uint16_t orbitAngle)
{
    using Banana::operator+;
    using Banana::operator*;
    const auto [sine, cosine] = Kinoko::EGG::Mathf::SinCosFIdx(float(int16_t(orbitAngle)) / 8192.f);
    const auto cross = Banana::TrailCross(frame.targetDirection, frame.targetUp);
    const auto lead = frame.targetDirection * 300.f + cross * (orbitRadius * sine) +
                      frame.targetDirection * (orbitRadius * cosine);
    const auto offset = frame.targetCenter + lead + frame.center * -1.f;
    auto requested = offset * response;
    if (frame.steerAroundBack && frame.velocity.x * requested.x + frame.velocity.z * requested.z < 0.f) {
        const float side = frame.velocity.z * requested.x - frame.velocity.x * requested.z;
        requested.x = side > 0.f ? frame.velocity.z : -frame.velocity.z;
        requested.z = side > 0.f ? -frame.velocity.x : frame.velocity.x;
    }
    const float lengthSquared = Banana::LaunchLengthSquared(requested);
    if (lengthSquared > speedLimit * speedLimit)
        requested = requested * (speedLimit * Kinoko::EGG::Mathf::frsqrt(lengthSquared));
    const auto velocity = Banana::InterpolateTrail(frame.velocity, requested, velocityBlend);
    return {offset, velocity, frame.center + velocity};
}

}
