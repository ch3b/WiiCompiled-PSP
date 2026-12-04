#pragma once

#include "item-fused-math.h"

#include "trail-motion.h"

namespace Banana {
struct ItemOwnerFrame {
    Vector center, bodyForward, bodyUp, smoothedUp, velocity, scale;
    float speed, cappedSpeedRatio, hopHeight;
    bool followBodyUp, wheelie;
};

struct WheelPivot {
    float localY, localZ, heightAboveCenter;
};

struct ItemOwnerAxes {
    Vector lateral, up, forward;
};

struct ItemOwner {
    ItemOwnerAxes axes;
    Vector anchor, motionDelta, scale;
    float wheelieOffset;
    bool movingForward;
};

inline ItemOwnerAxes ItemOwnerBasis(Vector up, Vector forward)
{
    using Kinoko::EGG::Mathf::frsqrt;
    up = up * frsqrt(LaunchLengthSquared(up));
    auto lateral = TrailCross(up,forward);
    lateral = lateral * frsqrt(LaunchLengthSquared(lateral));
    return {lateral,up,TrailCross(lateral,up)};
}

// Item::PlayerObj::UpdateParams consumes the previous scale and anchor before
// refreshing those snapshots. Both trail and launch read this same state.
inline void UpdateItemOwner(ItemOwner& state, const ItemOwnerFrame& owner,
                            WheelPivot pivot, float anchorForward)
{
    const auto previous = state.anchor;
    state.axes = ItemOwnerBasis(InterpolateTrail(state.axes.up,
        owner.followBodyUp ? owner.bodyUp : owner.smoothedUp,.2f),owner.bodyForward);
    if (owner.wheelie) {
        const float height = (pivot.localY * owner.bodyUp.y + pivot.localZ * owner.bodyForward.y) -
                              pivot.heightAboveCenter;
        state.wheelieOffset += .2f * (height - state.wheelieOffset);
    } else {
        state.wheelieOffset *= .85f;
    }
    auto center = owner.center;
    center.y += state.wheelieOffset;
    state.anchor = center + state.axes.forward * (anchorForward * state.scale.z);
    state.motionDelta = {state.anchor.x - previous.x,state.anchor.y - previous.y,state.anchor.z - previous.z};
    const auto forward = state.axes.forward;
    const auto velocity = owner.velocity;
    state.movingForward = owner.followBodyUp ||
        KartItem::FusedMultiplyAdd(forward.x,velocity.x,forward.y * velocity.y) + forward.z * velocity.z > 0.f;
    state.scale = owner.scale;
}
}
