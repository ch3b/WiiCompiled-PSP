#pragma once

#include "red-shell-contact.h"

#include <game/field/CollisionDirector.hh>

namespace RedShell {
// 807B4ED8 uses 8078F784 to push the shell's sphere along its previous/current segment.
[[nodiscard]] inline RouteContact SweepCourseMask(Banana::Vector previous, Banana::Vector current,
                                                 float radius, unsigned timeOffset, uint32_t mask)
{
    using namespace Kinoko::Field;
    CollisionInfo collision{};
    KCLTypeMask hits{};
    if (!CollisionDirector::Instance()->checkSphereFullPush(radius, {current.x, current.y, current.z},
            {previous.x, previous.y, previous.z}, KCLTypeMask(mask), &collision, &hits, timeOffset))
        return {};
    return {{collision.tangentOff.x, collision.tangentOff.y, collision.tangentOff.z},
            {collision.floorNrm.x, collision.floorNrm.y, collision.floorNrm.z},
            static_cast<uint32_t>(hits), true,
            {collision.wallNrm.x, collision.wallNrm.y, collision.wallNrm.z},
            {collision.bbox.min.x, collision.bbox.min.y, collision.bbox.min.z},
            {collision.bbox.max.x, collision.bbox.max.y, collision.bbox.max.z},
            collision.floorDist, collision.wallDist, collision.perpendicularity};
}
[[nodiscard]] inline RouteContact SweepRouteContact(Banana::Vector previous, Banana::Vector current,
                                                    float radius, unsigned timeOffset, bool airMode)
{
    return SweepCourseMask(previous, current, radius, timeOffset, RouteContactMask(airMode));
}

}
