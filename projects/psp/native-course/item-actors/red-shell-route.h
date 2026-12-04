#pragma once

#include "item-fused-math.h"

#include "item-route-data.h"

#include <cmath>
#include <limits>

namespace RedShell {
inline constexpr float JunctionSearchFraction = 0x1.54fdf4p-2f;

struct RouteStep {
    uint8_t point;
    uint8_t forward;
    Banana::Vector position;
};

// Set an actor's route sample as in 807B99D4.
inline void SetRouteSample(const KartItem::RouteData& route, uint8_t point,
                           uint8_t forward, RouteStep& sample)
{
    sample.point = point;
    sample.forward = forward;
    if (point != KartItem::RouteData::PointLinks::NoPoint)
        sample.position = route.ReadPoint(point).position;
}

// At a junction, the source searches forward from the target's item point.
[[nodiscard]] inline bool StepTowardTarget(const KartItem::RouteData& route,
                                           const RouteStep& current, uint8_t targetPoint,
                                           int raceParameter, RouteStep& next)
{
    const auto links = route.Links(current.point);
    const auto& leaving = current.forward ? links.next : links.previous;
    const unsigned leavingCount = current.forward ? links.nextCount : links.previousCount;
    const auto opposite = route.Links(leaving[0]);
    const auto& entering = current.forward ? opposite.previous : opposite.next;
    const unsigned enteringCount = current.forward ? opposite.previousCount : opposite.nextCount;
    if (leavingCount <= 1 && enteringCount <= 1) return false;

    const int searchSteps = static_cast<int>(JunctionSearchFraction * static_cast<float>(raceParameter));
    for (int step = 0; step < searchSteps; ++step) {
        for (unsigned i = 0; i < leavingCount + enteringCount; ++i) {
            auto candidate = i < leavingCount ? leaving[i] : entering[i - leavingCount];
            if (candidate != targetPoint) continue;
            bool reverse = i >= leavingCount;
            if (candidate == current.point) {
                if (enteringCount <= 1) continue;
                const int following = (int(i) + 1 - int(leavingCount)) % int(enteringCount);
                const unsigned alternative = leavingCount + following;
                candidate = alternative < leavingCount ? leaving[alternative] : entering[alternative - leavingCount];
                reverse = !leavingCount;
            }
            SetRouteSample(route, candidate, reverse ? static_cast<uint8_t>(!current.forward) : current.forward,
                           next);
            return true;
        }
        targetPoint = route.Links(targetPoint).next[0];
    }
    return false;
}

// Straight-through path in the supplied 807B91E4 item-route selection.
[[nodiscard]] inline bool StepWithoutJunction(const KartItem::RouteData& route,
                                               const RouteStep& current, RouteStep& next)
{
    const auto links = route.Links(current.point);
    const auto candidate = current.forward ? links.next[0] : links.previous[0];
    const auto opposite = route.Links(candidate);
    const auto leaving = current.forward ? links.nextCount : links.previousCount;
    const auto entering = current.forward ? opposite.previousCount : opposite.nextCount;
    if (leaving > 1 || entering > 1) return false;
    SetRouteSample(route, candidate, current.forward, next);
    return true;
}

[[nodiscard]] inline float DistanceSquared(Banana::Vector from, Banana::Vector to)
{
    const float x = from.x - to.x;
    const float y = from.y - to.y;
    const float z = from.z - to.z;
    return KartItem::FusedMultiplyAdd(x, x, y * y) + z * z;
}

// Positional fallback in 807B9514 after the route search has no matching branch.
inline void StepByPosition(const KartItem::RouteData& route, const RouteStep& current,
                           const Banana::Vector* target, RouteStep& next)
{
    constexpr uint8_t NoPoint = KartItem::RouteData::PointLinks::NoPoint;
    constexpr float DirectionRange = 15000.f; // StaticR 808A62AC
    const auto links = route.Links(current.point);
    const auto& leaving = current.forward ? links.next : links.previous;
    const unsigned leavingCount = current.forward ? links.nextCount : links.previousCount;
    const auto opposite = route.Links(leaving[0]);
    uint8_t chosen = leaving[0];
    float best = std::numeric_limits<float>::max();
    if (target) {
        const auto aligned = [&](KartItem::RouteData::Point point) {
            const auto setting = static_cast<int16_t>(point.settings[1]);
            if (setting % 100 / 10 != 0) return false;
            const float x = target->x - current.position.x;
            const float z = target->z - current.position.z;
            return x * (point.position.x - current.position.x) +
                   z * (point.position.z - current.position.z) > 0.f;
        };
        const float dx = target->x - current.position.x;
        const float dz = target->z - current.position.z;
        if (KartItem::FusedMultiplyAdd(dz, dz, dx * dx) < DirectionRange * DirectionRange) {
            for (unsigned i = 0; i < leavingCount; ++i) {
                const auto candidate = leaving[i];
                const auto point = route.ReadPoint(candidate);
                if (!aligned(point)) continue;
                const float distance = DistanceSquared(point.position, *target);
                if (distance < best) {
                    best = distance;
                    chosen = candidate;
                }
            }
        }
        if (!current.forward && opposite.nextCount > 1) {
            const auto entering = route.Links(chosen);
            for (unsigned i = 0; i < opposite.nextCount; ++i) {
                const auto candidate = entering.next[i];
                if (candidate == current.point || candidate == NoPoint) continue;
                SetRouteSample(route, candidate, 1, next);
                return;
            }
        }
    }
    SetRouteSample(route, chosen, current.forward, next);
}

inline void NextRouteStep(const KartItem::RouteData& route, const RouteStep& current,
                          const Banana::Vector* target, uint8_t targetPoint,
                          int raceParameter, bool searchJunctions, RouteStep& next)
{
    if (StepWithoutJunction(route, current, next)) return;
    if (target && searchJunctions && StepTowardTarget(route, current, targetPoint, raceParameter, next)) return;
    StepByPosition(route, current, target, next);
}
}
