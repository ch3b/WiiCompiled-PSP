#pragma once

#include "item-fused-math.h"

#include "banana-direction.h"

namespace Banana {
struct ItemButtonEdges {
    bool held, pressed, released;
};

constexpr ItemButtonEdges ReadItemButton(bool wasHeld, bool held)
{
    return {held, held && !wasHeld, wasHeld && !held};
}

enum class TrailRelease { Keep, Input, Forced };

constexpr TrailRelease SelectTrailRelease(bool suppressLocalUse, bool acceptedRelease,
                                          bool activeHolder, bool waiting, bool eject)
{
    if (suppressLocalUse) return TrailRelease::Keep;
    if (eject) return TrailRelease::Forced;
    return acceptedRelease && activeHolder && !waiting ? TrailRelease::Input : TrailRelease::Keep;
}

struct TrailActorRelease {
    unsigned attachedCount;
    uint32_t flags;
    Vector releaseVector;
};

// Item::PlayerObj::TrailUpdate detaches the same actor that was tethered.
// Launch returns the actor's forward-launch flag.
template <typename Detach, typename OnRelease, typename LaunchActor, typename OnTetherEnd>
void FinishTrailRelease(TrailActorRelease& state, bool applyRearModifier, Vector authoredRelease,
                        Detach detach, OnRelease onRelease, LaunchActor launch, OnTetherEnd onTetherEnd)
{
    --state.attachedCount;
    detach();
    onRelease();
    state.flags &= ~1u;
    if (!launch(state.flags)) {
        state.flags &= ~0x02000000u;
        if (applyRearModifier) state.flags |= 0x00100000u;
    }
    if (!(state.flags & 0xC0u)) state.releaseVector = authoredRelease;
    onTetherEnd();
}

struct TrailBasis {
    Vector right, up, rear;
};

struct TrailStart {
    Vector kartForward;
    Vector rear;
    Vector anchor;
    Vector center;
    TrailBasis basis;
    float verticalResponse, responseChange, verticalFollow, horizontalFollow;
};

inline Vector TrailCross(Vector a, Vector b)
{
    return {KartItem::FusedMultiplyAdd(a.y, b.z, -(a.z * b.y)),
            -KartItem::FusedMultiplyAdd(a.x, b.z, -(a.z * b.x)),
            -KartItem::FusedMultiplyAdd(a.y, b.x, -(a.x * b.y))};
}

inline TrailBasis BuildTrailBasis(Vector up, Vector rear)
{
    using Kinoko::EGG::Mathf::frsqrt;
    // Item's basis routine consumes the rear axis first, then corrects
    // the two perpendicular columns around that axis.
    rear = rear * frsqrt(LaunchLengthSquared(rear));
    Vector right = TrailCross(up, rear);
    right = right * frsqrt(LaunchLengthSquared(right));
    return {right, TrailCross(rear, right), rear};
}

// Item::PlayerObj::TrailPrepare. This path is shared by single Banana,
// Green Shell, and Red Shell item holders.
inline TrailStart PrepareTrail(Vector kartCenter, Vector kartForward, Vector kartUp,
                               float rearExtent, float verticalExtent, float kartScale,
                               float scaleY, float objectHeight, unsigned object)
{
    const auto rear = kartForward * -1.f;
    const auto anchor = kartCenter + rear * ((40.f + rearExtent) * kartScale);
    const auto center = anchor + kartUp * (objectHeight + verticalExtent * scaleY);
    // Original object mask 0x23 flips the model axis for objects 0, 1 and 5.
    const auto basis = BuildTrailBasis(kartUp, object < 32 && ((1u << object) & 0x23) ?
                                             kartForward : rear);
    return {kartForward, rear, anchor, center, basis, 0.f, 0.f, .1f, .1f};
}
}
