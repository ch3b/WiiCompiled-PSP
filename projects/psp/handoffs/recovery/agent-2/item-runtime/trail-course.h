#pragma once

#include "trail-motion.h"
#include <game/field/CollisionDirector.hh>

namespace Banana {
// Single-trail update invokes uncached, non-push CourseMgr::IsColliding.
inline bool QueryTrailCourse(Vector center, Vector previous, float radius, uint32_t mask,
                             Vector& limit)
{
    using namespace Kinoko::Field;
    CollisionInfo collision{};
    const bool hit = CollisionDirector::Instance()->checkSphereFull(radius,
        {center.x, center.y, center.z}, {previous.x, previous.y, previous.z}, KCLTypeMask(mask),
        &collision, nullptr, 0);
    if (hit) limit = {collision.tangentOff.x, collision.tangentOff.y, collision.tangentOff.z};
    return hit;
}
}
