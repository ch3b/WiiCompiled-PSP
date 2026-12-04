#pragma once

#include "item-route-data.h"
#include "race-power-items.h"
#include "trail-motion.h"

namespace KartItem {

// 8059DAE4 compares the kart's distance from the ITPT segment against
// the interpolated radius along a nondegenerate segment.
inline bool BulletOutsideRouteRadius(Banana::Vector fromKartToCurrent,
                                     Banana::Vector fromPreviousToCurrent,
                                     float previousRadius, float currentRadius)
{
    const auto segment = fromPreviousToCurrent;
    const float lengthSquared = Banana::LaunchLengthSquared(segment);
    if (lengthSquared == 0.f)
        return false;

    const float projection = fromKartToCurrent.x * segment.x +
                             fromKartToCurrent.y * segment.y +
                             fromKartToCurrent.z * segment.z;
    const float fraction = projection / lengthSquared;
    const auto lateral = segment * fraction + fromKartToCurrent * -1.f;
    const float radius = currentRadius + std::clamp(fraction, 0.f, 1.f) *
                                            (previousRadius - currentRadius);
    return Banana::LaunchLengthSquared(lateral) > radius * radius;
}

struct BulletRoute {
    static constexpr auto NoPoint = RouteData::PointLinks::NoPoint;

    uint8_t current = NoPoint, previous = NoPoint, flags = 0;
    unsigned visualTick = 0;
    BulletDuration duration{};
    BulletGravityState gravity{};
    Banana::Vector modelUp{0.f, 1.f, 0.f};

    bool Start(const RouteData& route, uint8_t itemPoint, unsigned place, unsigned racerCount)
    {
        if (itemPoint >= route.PointCount()) return false;
        *this = {};
        current = itemPoint;
        flags = BulletPointFlags(route.ReadPoint(current).settings);
        duration.targetPlace = BulletTargetPlace(place, racerCount);
        return true;
    }

    struct PathSample {
        Banana::Vector position;
        float radius;
    };

    // 8059CF04 reads the original ITPT and optionally raises the
    // aiming point by 100 Wii units when the route requests lift.
    PathSample Sample(const RouteData& route, bool lift) const
    {
        const auto point = route.ReadPoint(current);
        auto position = point.position;
        if (lift) position.y += 100.f;
        return {position, point.radius * 50.f};
    }

    // 8059C44C only preserves the vertical heading component on the
    // wall collision branch. Ground elevation is managed separately.
    Banana::Vector Aim(const RouteData& route, Banana::Vector kartPosition, bool lift,
                       bool wallContact, Banana::Vector fallback) const
    {
        auto delta = Sample(route, lift).position + kartPosition * -1.f;
        if (!wallContact) delta.y = 0.f;
        return Banana::NormalizeTrail(delta, fallback);
    }

    // 8059CB54 qualifies the original ITPT plane crossing using the
    // horizontal segment normal, with no authority to advance on a degenerate segment.
    bool PassedCurrent(const RouteData& route, Banana::Vector kartPosition) const
    {
        if (current == NoPoint) return false;
        // 8059CE24 looks up connection zero on the first crossing.
        const auto preceding = previous == NoPoint ? route.Links(current).previous[0] : previous;
        if (preceding == NoPoint) return false;
        const auto point = route.ReadPoint(current).position;
        const auto before = route.ReadPoint(preceding).position;
        const auto normal = point + before * -1.f;
        if (Banana::LaunchLengthSquared(normal) < 0x1p-23f) return false;
        return (kartPosition.x - point.x) * normal.x + (kartPosition.z - point.z) * normal.z > 0.f;
    }

    // 8059C338–8059C3F8 limits a crossed plane to the neighborhood of the
    // current ITPT before selecting its successor.
    bool CanAdvance(const RouteData& route, Banana::Vector kartPosition, bool lift) const
    {
        if (!PassedCurrent(route, kartPosition)) return false;
        const auto point = Sample(route, lift);
        const float radius = std::clamp(point.radius, 700.f, 1000.f);
        const float dx = point.position.x - kartPosition.x;
        const float dz = point.position.z - kartPosition.z;
        return dx * dx + dz * dz < radius * radius;
    }

    // Kart::Killer selects connection zero when it passes an ITPT,
    // including at the end of an authored item point group.
    bool Advance(const RouteData& route)
    {
        if (current == NoPoint) return false;
        const auto next = route.Links(current).next[0];
        if (next >= route.PointCount()) return false;
        previous = current;
        current = next;
        flags = BulletPointFlags(route.ReadPoint(current).settings);
        return true;
    }
};

}
