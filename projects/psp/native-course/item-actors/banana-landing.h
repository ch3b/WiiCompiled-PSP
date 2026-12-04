#pragma once

#include "banana-flight.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace Banana {
struct SineRow {
    float sine, cosine, sineDelta, cosineDelta;
};
using SineTable = std::array<SineRow, 256>;

struct SupportProbe {
    Vector position;
    float radius;
};

struct Landing {
    float slideTicks;
    Vector modelUp;
    bool sliding, supported;
};

// ObjThrowable's second, non-pushing collision query after reaching a road.
constexpr unsigned SupportMask = 0x20e80fff;

inline SupportProbe RoadProbe(Vector corrected, Vector normal, float radius)
{
    return {{corrected.x + normal.x * -radius, corrected.y + normal.y * -radius,
             corrected.z + normal.z * -radius}, radius * .01f};
}

// The flat-enough road branch in 807B7570 and support handling in 807A234C.
template <typename CheckSupport>
void ResolveRoad(Flight& flight, Landing& landing, Vector push, Vector normal, float radius,
                 FlightProperties properties, unsigned age, bool needsNewSupport,
                 const SineTable& sineTable, CheckSupport checkSupport)
{
    flight.position.x += push.x;
    flight.position.y += push.y;
    flight.position.z += push.z;
    landing.slideTicks -= 1.f;
    if (landing.slideTicks >= 0.f) {
        const float normalSpeed = std::fma(flight.velocity.x, normal.x,
                                          flight.velocity.y * normal.y) + flight.velocity.z * normal.z;
        flight.velocity.x = (flight.velocity.x - normal.x * normalSpeed) * .55f;
        flight.velocity.y = (flight.velocity.y - normal.y * normalSpeed) * .55f;
        flight.velocity.z = (flight.velocity.z - normal.z * normalSpeed) * .55f;
        landing.modelUp = normal;
        landing.sliding = true;
        return;
    }
    if (checkSupport(RoadProbe(flight.position, normal, radius))) {
        if (!needsNewSupport) {
            landing.modelUp = normal;
            landing.supported = true;
        }
        return;
    }

    // The original writes age * 50 as an unsigned halfword, then converts it to angle units.
    const float index = float(uint16_t(age * 50u)) * (1.f / 256.f);
    const auto whole = unsigned(index);
    const float fraction = index - float(whole);
    const auto& row = sineTable[whole];
    flight.velocity.x = std::fma(row.sineDelta, fraction, row.sine) * .5f;
    flight.velocity.z = std::fma(row.cosineDelta, fraction, row.cosine) * .5f;
    if (flight.velocity.y > 0.f) {
        flight.velocity.y = 0.f;
    } else if (flight.velocity.y > -properties.gravity) {
        flight.velocity.y = -properties.gravity;
    }
}
}
