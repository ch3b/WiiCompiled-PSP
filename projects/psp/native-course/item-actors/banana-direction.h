#pragma once

#include "item-fused-math.h"

#include "banana-launch.h"

#include "egg/math/Math.hh"

namespace Banana {
// Item::Player::Update latches direction from the vertical race-input stick.
inline uint16_t UpdateDirectionFlags(uint16_t previous, float stickY)
{
    constexpr uint16_t Forward = 0x10;
    constexpr uint16_t Backward = 0x20;
    uint16_t flags = previous & (Forward | Backward);
    if (stickY > .6f) flags |= Forward;
    else if (stickY < .1f) flags &= ~Forward;
    if (stickY < -.6f) flags |= Backward;
    else if (stickY > -.1f) flags &= ~Backward;
    return flags;
}

struct DirectionOwner {
    Vector lateral;
    float driftContribution;
    float kartBaseSpeed;
    float directionY;
    bool movingForward;
};

inline Vector operator*(Vector axis, float scale)
{
    return {axis.x * scale, axis.y * scale, axis.z * scale};
}

inline Vector operator+(Vector axis, Vector offset)
{
    return {axis.x + offset.x, axis.y + offset.y, axis.z + offset.z};
}

inline float LaunchLengthSquared(Vector axis)
{
    return KartItem::FusedMultiplyAdd(axis.z, axis.z, axis.x * axis.x) + axis.y * axis.y;
}

inline Vector ShapeDirection(Vector axis, Vector up, float vertical)
{
    using Kinoko::EGG::Mathf::frsqrt;
    using Kinoko::EGG::Mathf::sqrt;
    float horizontal = axis.x * axis.x + axis.z * axis.z;
    if (horizontal < .0001f) {
        axis = up;
        horizontal = axis.x * axis.x + axis.z * axis.z;
    }
    if (horizontal > 0.f) {
        const float scale = sqrt((1.f - vertical * vertical) / horizontal);
        axis = {axis.x * scale, vertical, axis.z * scale};
    } else {
        axis = {0.f, vertical > 0.f ? 1.f : -1.f, 0.f};
    }
    const float length = LaunchLengthSquared(axis);
    return length > 0.f ? axis * frsqrt(length) : axis;
}

// Shared part of Item::PlayerObj forward and rear launch direction before surface shaping.
inline LaunchDirection ResolveLaunchAxis(const LaunchOwner& owner, const DirectionOwner& state,
                                              bool forward, float speed, float multiplier, float cap)
{
    const auto motion = owner.motionDelta;
    const float length = Kinoko::EGG::Mathf::sqrt(LaunchLengthSquared(motion));
    Vector axis = owner.forward;
    if (forward) {
        if (state.movingForward) {
            speed += length * multiplier;
            axis = axis * cap;
            const float projected = KartItem::FusedMultiplyAdd(axis.x, motion.x, axis.y * motion.y) +
                                    axis.z * motion.z;
            if (projected > 0.f) {
                axis = axis + motion;
            }
            const float lateral = (-owner.cappedSpeedRatio * state.driftContribution) * 20.f;
            axis = axis + state.lateral * lateral;
        } else {
            speed -= length;
        }
    } else {
        if (state.movingForward) {
            speed -= std::min(length, state.kartBaseSpeed);
            axis = axis * cap;
            axis.x += motion.x;
            axis.z += motion.z;
        } else {
            speed += length * multiplier;
        }
        axis = axis * -1.f;
    }
    return {axis, speed};
}
inline LaunchDirection ResolveLaunchDirection(const LaunchOwner& owner, const DirectionOwner& state,
                                              bool forward, float speed, float multiplier, float cap)
{
    auto launch = ResolveLaunchAxis(owner, state, forward, speed, multiplier, cap);
    launch.direction = ShapeDirection(launch.direction, owner.up, state.directionY);
    return launch;
}

}
