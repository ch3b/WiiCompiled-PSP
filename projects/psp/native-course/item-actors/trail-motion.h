#pragma once

#include "item-fused-math.h"

#include "banana-trail.h"

namespace Banana {
struct TrailFrame {
    Vector kartCenter, kartForward, kartUp, motionDelta;
    Vector previousCollisionPosition;
    float rearExtent, verticalExtent, kartScale, scaleY, radius, speedBonus;
    unsigned object, attachedCount;
    bool zeroMotionDelta, stripForwardMotion, resetBlend, refreshVerticalBlend;
};

struct TrailMotion {
    TrailStart trail;
    Vector courseOffset;
};

inline Vector InterpolateTrail(Vector from, Vector to, float amount)
{
    return {KartItem::FusedMultiplyAdd(to.x - from.x, amount, from.x),
            KartItem::FusedMultiplyAdd(to.y - from.y, amount, from.y),
            KartItem::FusedMultiplyAdd(to.z - from.z, amount, from.z)};
}

inline Vector NormalizeTrail(Vector value, Vector fallback)
{
    const auto length = LaunchLengthSquared(value);
    return length > 0.f ? value * Kinoko::EGG::Mathf::frsqrt(length) : fallback;
}

constexpr uint32_t TrailCourseMask = 0x20e80fffu;

// Item::PlayerObj's per-frame single tether movement and actor orientation.
template <typename Query>
void AdvanceTrail(TrailMotion& motion, const TrailFrame& frame, Query query)
{
    auto& trail = motion.trail;
    Vector delta = frame.zeroMotionDelta ? Vector{} : frame.motionDelta;
    if (!frame.zeroMotionDelta && frame.stripForwardMotion) {
        const auto axis = frame.kartForward;
        const float projected = KartItem::FusedMultiplyAdd(delta.x, axis.x, delta.y * axis.y) + delta.z * axis.z;
        const auto along = axis * projected;
        delta = {delta.x - along.x, delta.y - along.y, delta.z - along.z};
    }
    delta = delta * .002f;
    delta.y = std::clamp(delta.y, -.3f, .3f);
    const auto target = frame.kartForward + delta;
    trail.verticalFollow = frame.resetBlend || frame.refreshVerticalBlend ?
        .27f : std::max(.1f, trail.verticalFollow - .01f);
    trail.horizontalFollow = frame.resetBlend ? .27f : std::max(.1f, trail.horizontalFollow - .01f);
    auto& forward = trail.kartForward;
    forward = {forward.x + trail.horizontalFollow * (target.x - forward.x),
               forward.y + trail.verticalFollow * (target.y - forward.y),
               forward.z + trail.horizontalFollow * (target.z - forward.z)};
    trail.rear = NormalizeTrail(forward, target) * -1.f;
    trail.anchor = frame.kartCenter + trail.rear * ((40.f + frame.rearExtent) * frame.kartScale);

    const float oldResponse = trail.verticalResponse;
    trail.verticalResponse = frame.attachedCount > 1 ? (oldResponse + .2f * frame.speedBonus) * .85f
                                         : (oldResponse + .82f * frame.speedBonus) * .59f;
    trail.responseChange = trail.verticalResponse - oldResponse;
    const float height = frame.radius + ((trail.verticalResponse - frame.speedBonus) + frame.verticalExtent * frame.scaleY);
    trail.center = trail.anchor + frame.kartUp * height;
    Vector displacement{};
    if (query(trail.center, frame.previousCollisionPosition, frame.radius, TrailCourseMask, displacement)) {
        motion.courseOffset = InterpolateTrail(motion.courseOffset, displacement, .2f);
    } else {
        motion.courseOffset = motion.courseOffset * .9f;
    }
    trail.center = trail.center + motion.courseOffset;

    auto modelAxis = frame.kartForward + trail.rear * 2.f;
    modelAxis.y += -.0007f * (trail.verticalResponse * trail.responseChange);
    modelAxis = NormalizeTrail(modelAxis, modelAxis);
    if (frame.object < 32 && ((1u << frame.object) & 0x23)) modelAxis = modelAxis * -1.f;
    auto up = InterpolateTrail(trail.basis.up, frame.kartUp, .08f);
    up = NormalizeTrail(up, up);
    trail.basis = BuildTrailBasis(up, modelAxis);
}
}
