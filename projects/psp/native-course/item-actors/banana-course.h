#pragma once

#include "banana-landing.h"
#include "course-contact.h"

namespace Banana {
enum class RoadStep { Airborne, Sliding, Landed, OtherContact };

inline RoadStep AdvanceRoad(Flight& flight, Landing& landing, Vector previous, float radius,
                            FlightProperties properties, unsigned age, unsigned timeOffset,
                            bool needsNewSupport, const SineTable& table, uint32_t* surfaceMask = nullptr)
{
    using namespace Kinoko::Field;
    landing.sliding = landing.supported = false;
    Predict(flight, properties);
    CollisionInfo collision{};
    KCLTypeMask hits{};
    if (!SweepCourse(previous, flight.position, radius, timeOffset, collision, hits)) {
        FinishWithoutContact(flight, properties, age);
        return RoadStep::Airborne;
    }
    if (surfaceMask) *surfaceMask = static_cast<uint32_t>(hits);
    auto* director = CollisionDirector::Instance();
    if (!(hits & KCLTypeMask(SupportMask)) ||
            !director->findClosestCollisionEntry(KCLTypeMask(SupportMask)) ||
            collision.floorNrm.y < .02f) {
        return RoadStep::OtherContact;
    }
    ResolveRoad(flight, landing, {collision.tangentOff.x, collision.tangentOff.y, collision.tangentOff.z},
                {collision.floorNrm.x, collision.floorNrm.y, collision.floorNrm.z}, radius,
                properties, age, needsNewSupport, table, [&](SupportProbe query) {
                    return director->checkSpherePartial(query.radius,
                        {query.position.x, query.position.y, query.position.z},
                        {flight.position.x, flight.position.y, flight.position.z},
                        KCLTypeMask(SupportMask), nullptr, nullptr, timeOffset);
                });
    if (landing.supported) return RoadStep::Landed;
    return landing.sliding ? RoadStep::Sliding : RoadStep::Airborne;
}
}
