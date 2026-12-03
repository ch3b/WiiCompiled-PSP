#pragma once

#include "banana-flight.h"

#include <game/field/CollisionDirector.hh>

namespace Banana {
// ObjThrowable passes this mask and the actor's current scaled radius to 8078F784.
inline bool SweepCourse(Vector previous, Vector predicted, float radius, unsigned timeOffset,
                        Kinoko::Field::CollisionInfo& collision, Kinoko::Field::KCLTypeMask& hits)
{
    using namespace Kinoko::Field;
    return CollisionDirector::Instance()->checkSphereFullPush(radius,
        {predicted.x, predicted.y, predicted.z}, {previous.x, previous.y, previous.z},
        KCLTypeMask(0x6cebdfff), &collision, &hits, timeOffset);
}
}
