#pragma once

#include "banana-direction.h"

namespace GreenShell {

// The mode-zero StickyRoad branch of 80794D1C projects the aim onto
// the plane perpendicular to the normalized sum of KartMove up and the item-owner forward basis.
inline Banana::Vector ShapeStickyDirection(Banana::Vector aim, Banana::Vector fallback,
                                           Banana::Vector kartMoveUp, Banana::Vector itemOwnerForward)
{
    using Banana::operator*;
    using Banana::operator+;
    using Kinoko::EGG::Mathf::frsqrt;
    if (aim.x * aim.x + aim.z * aim.z < .0001f) aim = fallback;
    auto up = kartMoveUp + itemOwnerForward * .2f;
    const float upLength = Banana::LaunchLengthSquared(up);
    if (upLength > 0.f) up = up * frsqrt(upLength);
    const float projection = std::fma(aim.x, up.x, aim.y * up.y) + aim.z * up.z;
    const auto normal = up * projection;
    aim = {aim.x - normal.x, aim.y - normal.y, aim.z - normal.z};
    const float length = Banana::LaunchLengthSquared(aim);
    return length > 0.f ? aim * frsqrt(length) : aim;
}
}
