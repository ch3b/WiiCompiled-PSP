#pragma once

#include <egg/math/Quat.hh>

#include <algorithm>
#include <cmath>
#include <limits>

namespace Kinoko::System {

// 80731044 projects the target into the road plane and turns the forward
// vector toward that projected direction by the action's configured weight.
[[nodiscard]] inline EGG::Vector3f CpuBlendedSteeringTarget(EGG::Vector3f forward,
        const EGG::Vector3f &targetOffset, const EGG::Vector3f &roadNormal, f32 weight) {
    const auto vertical = roadNormal * (targetOffset.dot(roadNormal) / roadNormal.ps_squareMag());
    auto target = targetOffset - vertical;
    target.normalise2();
    forward.normalise2();
    auto blended = forward + (target - forward) * weight;
    blended.normalise2();
    return blended;
}

// 80731618–80731698 tracks the previous outside-drift angle in
// radians. Only a live manual drift applies the bounded delta to body yaw.
[[nodiscard]] inline f32 UpdateCpuOutsideDriftBodyYaw(f32 &priorRadians,
        f32 outsideDriftDegrees, bool manualDrift) {
    constexpr f32 DegreesToRadians = 0.01745329238474369f;
    constexpr f32 MaximumStep = 0.08f;
    constexpr f32 Gain = 0.5f;
    const f32 angle = DegreesToRadians * outsideDriftDegrees;
    const f32 difference = angle - priorRadians;
    priorRadians = angle;
    if (!manualDrift || std::abs(difference) <= std::numeric_limits<f32>::epsilon()) return 0.0f;
    return -std::clamp(difference, -MaximumStep, MaximumStep) * Gain;
}

// 80731148 applies the correction in world space and normalizes mainRot.
[[nodiscard]] inline EGG::Quatf ApplyCpuBodyYaw(const EGG::Quatf &body,
        const EGG::Vector3f &axis, f32 radians) {
    EGG::Quatf correction;
    correction.setAxisRotation(radians, axis);
    auto result = correction * body;
    result.normalise();
    return result;
}

// Source 807312D0. The caller provides the road normal and its authored gain.
[[nodiscard]] inline f32 CpuSteeringFromTarget(EGG::Vector3f forward,
        const EGG::Vector3f &targetOffset, const EGG::Vector3f &roadNormal, f32 gain) {
    const auto vertical = roadNormal * (targetOffset.dot(roadNormal) / roadNormal.ps_squareMag());
    auto target = targetOffset - vertical;
    target.normalise2();
    forward.normalise2();

    const f32 direction = forward.cross(roadNormal).dot(target) > 0.0f ? 1.0f : -1.0f;
    const f32 angle = EGG::Mathf::atan2(forward.cross(target).length(), forward.dot(target));
    const f32 magnitude = angle > 0.0f ? angle : -angle;
    return std::clamp((gain * magnitude) * direction, -1.0f, 1.0f);
}

} // namespace Kinoko::System
