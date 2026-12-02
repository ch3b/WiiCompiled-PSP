#pragma once

#include "egg/math/Matrix.hh"

namespace RaceFx {

// PAL BodyBike's handle attachment applies the authored pivot and then its
// controller's local Y rotation. The parent matrix already contains the
// bike's physical pose.
inline Kinoko::EGG::Matrix34f BikeHandlePose(const Kinoko::EGG::Matrix34f& base,
    const Kinoko::EGG::Vector3f& pivot, const Kinoko::EGG::Vector3f& angles,
    const Kinoko::EGG::Vector3f& scale, float yawDegrees)
{
    using Kinoko::EGG::Matrix34f;
    using Kinoko::EGG::Vector3f;
    constexpr float ToRadians = 0x1.1df46ap-6f;
    Matrix34f handle, yaw;
    handle.makeRT(angles * ToRadians, Vector3f(pivot.x * scale.x, pivot.y * scale.y, pivot.z * scale.z));
    yaw.makeR({0.0f, yawDegrees * ToRadians, 0.0f});
    return base.multiplyTo(handle).multiplyTo(yaw);
}

}
