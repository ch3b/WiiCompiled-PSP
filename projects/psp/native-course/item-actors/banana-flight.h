#pragma once

#include <algorithm>

namespace Banana {
struct Vector {
    float x, y, z;
};

struct Flight {
    Vector position, velocity;
};

struct FlightProperties {
    float gravity, drag;
};

// The two ObjBanana::Update call sites for shared ObjThrowable flight.
constexpr FlightProperties ThrownFlight{2.2f, 0.999f};
constexpr FlightProperties DroppedFlight{1.8f, 0.970f};

// ObjThrowable 807B7570 integrates before the CourseMgr swept sphere query.
inline void Predict(Flight& flight, FlightProperties properties)
{
    flight.position.x += flight.velocity.x;
    flight.position.y += flight.velocity.y;
    flight.position.z += flight.velocity.z;
    flight.velocity.x *= properties.drag;
    flight.velocity.y *= properties.drag;
    flight.velocity.z *= properties.drag;
}

// The original no-contact branch applies gravity after the swept sphere query.
inline void FinishWithoutContact(Flight& flight, FlightProperties properties, int airborneAge)
{
    const float limit = std::clamp(100.f + 150.f * (float(airborneAge) - 150.f) / (30.f - 150.f),
                                   100.f, 250.f);
    flight.velocity.y = std::max(flight.velocity.y - properties.gravity, -limit);
}
}
