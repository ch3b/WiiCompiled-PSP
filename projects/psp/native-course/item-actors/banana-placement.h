#pragma once

#include "banana-flight.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>

namespace Banana {
struct Placement {
    Vector supportPoint;
    float landingImpulse;
    uint32_t surfaceMask;
};

// ObjHolder::OnFinishThrow keeps placed entries ahead of the still-airborne entries.
inline void FinishActiveThrow(std::span<uint32_t> active, unsigned& placedCount, uint32_t actor)
{
    const auto firstAirborne = active.begin() + placedCount;
    const auto match = std::find(firstAirborne, active.end(), actor);
    if (match != active.end()) {
        std::iter_swap(firstAirborne, match);
        ++placedCount;
    }
}

// ObjBanana::Update doubles the impact when the object's bit 25 flight mode is active.
inline Placement Place(Flight& flight, Vector up, float radius, bool doubleImpact, uint32_t surfaceMask)
{
    const float speed = doubleImpact ? 2.f * flight.velocity.y : flight.velocity.y;
    const float landingImpulse = std::max(-std::fabs(speed) * .1f, -.36f);
    const Vector support{flight.position.x + up.x * -radius, flight.position.y + up.y * -radius,
                         flight.position.z + up.z * -radius};
    flight.velocity = {};
    return {support, landingImpulse, surfaceMask};
}

struct PlacedContactSize {
    float extent, offsetExtent;
};

// The two ObjThrowable::OnFinishThrow collider branches use the Banana property
// row's 29-unit placed extent, scaled by 2. The flagged branch includes the
// offset returned by the supplied surface-contact helper.
inline PlacedContactSize ContactSize(float surfaceOffset)
{
    constexpr float extent = 29.f * 2.f;
    return {extent, extent + surfaceOffset};
}
}
