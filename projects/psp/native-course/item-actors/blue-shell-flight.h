#pragma once

#include "banana-flight.h"
#include "item-blast.h"

#include <algorithm>
#include <cstdint>

namespace KartItem {

struct BlueShellFlight {
    enum class Phase : uint8_t { Route, Home = 2, Dive, Hover, Explosion };

    // StaticR constants at 808A5C24 through 808A5C40.
    static constexpr float ApproachSpeed = 130.f;
    static constexpr float ApproachSpeedStep = 8.f;
    static constexpr float DiveDistanceSquared = 640000.f;

    Phase phase = Phase::Route;
    float speed = 0.f;
    float height = 0.f;
    float verticalSpeed = 0.f;
    unsigned hoverTicks = 0;
    unsigned divePosition = 0;
    uint16_t rotation = 0;
    ExpandingItemBlast blast{};

    constexpr void BeginHoming() { phase = Phase::Home; }

    // 807AD824 adjusts the horizontal speed, steers relative to the
    // selected kart, then checks the horizontal distance for the dive.
    template <class Steer>
    void StepHoming(Steer steer)
    {
        ApproachTargetSpeed();
        const auto offset = steer(.5f, speed, height);
        if (offset.x * offset.x + offset.z * offset.z < DiveDistanceSquared)
            phase = Phase::Dive;
    }

    // 807AD958 passes the accumulating turn rate to 807B4400, which
    // adds that rate to the packed path position and uses its low short
    // for the target-relative rotation.
    template <class Steer>
    bool StepDive(bool alternateTargetPath, Steer steer)
    {
        ApproachTargetSpeed();
        verticalSpeed -= 7.5f;
        rotation = uint16_t(rotation + 35);
        height -= divePosition < 32768 ? 4.f : 8.f;
        divePosition += rotation;
        steer(alternateTargetPath ? .3f : .5f, alternateTargetPath ? speed : 600.f,
              height, uint16_t(divePosition));
        if (divePosition < 65536u + 8000u) return false;
        phase = Phase::Hover;
        hoverTicks = 0;
        return true;
    }

    // 807ADC5C changes the phase on tick 25. Finish the current hover
    // movement on that tick before the explosion starts.
    template <class Move>
    bool StepHover(Move move)
    {
        const bool done = ++hoverTicks > 24;
        speed += .05f;
        height = std::max(height - .063f, .3f);
        move(speed, height);
        return done;
    }

    constexpr void BeginExplosion(float initialScale)
    {
        phase = Phase::Explosion;
        blast = {0, initialScale, 0};
    }

    struct BlastCues { bool impactCamera, hide, release, active; };

    // 807AE34C checks the phase timer before updating the collision scale.
    constexpr BlastCues StepExplosion()
    {
        const auto age = blast.age;
        const bool active = blast.Advance();
        return {age == 10, age == 30, age == 42, active};
    }

private:
    constexpr void ApproachTargetSpeed()
    {
        if (speed < ApproachSpeed) speed = std::min(speed + ApproachSpeedStep, ApproachSpeed);
        else speed = std::max(speed - ApproachSpeedStep, ApproachSpeed);
    }
};

}
