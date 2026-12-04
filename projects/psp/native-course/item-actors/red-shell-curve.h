#pragma once

#include "red-shell-phase.h"

namespace RedShell {
struct RouteCurve {
    Banana::Vector start, startControl, endControl, end;
    float length, distanceScale;
};

// 807B7E6C evaluates all three axes. 807B8010 uses linear height for this same curve.
[[nodiscard]] inline Banana::Vector EvaluateRouteCurve(const RouteCurve& curve, float progress,
                                                        bool linearHeight)
{
    const float rest = 1.f - progress;
    const float shared = (3.f * progress) * rest;
    const auto position = ((curve.start * (rest * (rest * rest)) +
                            curve.startControl * (shared * rest)) +
                           curve.endControl * (shared * progress)) +
                          curve.end * (progress * (progress * progress));
    return {position.x,
            linearHeight ? curve.start.y + progress * (curve.end.y - curve.start.y) : position.y,
            position.z};
}

// 807B80E0 sets the two Bezier controls and measures eight equal parameter steps.
[[nodiscard]] inline RouteCurve BuildRouteCurve(const InitialRouteCurve& points)
{
    const auto subtract = [](Banana::Vector a, Banana::Vector b) -> Banana::Vector {
        return {a.x - b.x, a.y - b.y, a.z - b.z};
    };
    const auto length = [](Banana::Vector v) {
        const float squared = Banana::LaunchLengthSquared(v);
        return squared > 0.f ? squared * Kinoko::EGG::Mathf::frsqrt(squared) : 0.f;
    };
    const auto unit = [&](Banana::Vector v) {
        const auto magnitude = length(v);
        return magnitude > 0.f ? v * (1.f / magnitude) : Banana::Vector{};
    };

    const float controlDistance = length(subtract(points.afterStart, points.start)) / 3.f;
    RouteCurve curve{points.start,
                     points.start + unit(subtract(points.afterStart, points.beforeStart)) * controlDistance,
                     points.afterStart + unit(subtract(points.end, points.start)) * -controlDistance,
                     points.afterStart, 0.f, 1.f};
    auto previous = EvaluateRouteCurve(curve, 0.f, false);
    for (unsigned step = 1; step <= 8; ++step) {
        const auto current = EvaluateRouteCurve(curve, float(step) * .125f, false);
        const auto delta = subtract(current, previous);
        const float squared = std::fma(delta.x, delta.x, delta.y * delta.y) + delta.z * delta.z;
        if (squared > 0.f) curve.length += squared * Kinoko::EGG::Mathf::frsqrt(squared);
        previous = current;
    }
    if (curve.length > 0.f) curve.distanceScale = 1.f / curve.length;
    return curve;
}

// 807B854C transfers excess travel distance to the following curve.
[[nodiscard]] inline bool ShiftRouteCurve(InitialRouteCurve& points, RouteCurve& curve,
                                          RouteFollowRate& rate, Banana::Vector nextPoint)
{
    const float remainingDistance = (rate.curveProgress - 1.f) * curve.length;
    points = {points.start, points.afterStart, points.end, nextPoint};
    curve = BuildRouteCurve(points);
    rate.curveDistanceScale = curve.distanceScale;
    rate.curveProgress = remainingDistance * rate.curveDistanceScale;
    rate.curveProgressRate = rate.curveRate * rate.curveDistanceScale;
    return rate.curveProgress >= 1.f;
}

// 807B4DDC–807B4EBC applies route position before the course sphere query.
inline void FollowCurvePosition(const RouteCurve& curve, const RouteFollowRate& rate,
                               bool followHeight, float verticalVelocity, float& gain,
                               Banana::Vector& position)
{
    const auto destination = EvaluateRouteCurve(curve, rate.curveProgress, true);
    if (followHeight && destination.y > position.y) position.y = destination.y;
    position.y += verticalVelocity;
    const float targetGain = rate.speed / (1000.f + rate.speed);
    position.x += gain * (destination.x - position.x);
    position.z += gain * (destination.z - position.z);
    constexpr float GainStep = .01f;
    if (targetGain > gain) {
        const float maximumGain = gain + GainStep;
        gain = maximumGain > targetGain ? targetGain : maximumGain;
    } else {
        const float minimumGain = gain - GainStep;
        gain = minimumGain < targetGain ? targetGain : minimumGain;
    }
}

struct RouteFollowState {
    InitialRouteCurve points;
    RouteCurve curve;
    RouteFollowRate rate;
    RouteStep current, upcoming;
    float gain = 1.f;
};

inline void FollowRouteTick(const KartItem::RouteData& route, const Banana::Vector* target,
    uint8_t targetPoint, int raceParameter, bool searchJunctions, float targetSpeed, float speedBlend,
    bool followHeight, float verticalVelocity, RouteFollowState& state, Banana::Vector& position)
{
    if (AdvanceRouteFollowRate(state.rate, targetSpeed, speedBlend)) {
        do {
            SetRouteSample(route, state.upcoming.point, state.upcoming.forward, state.current);
            NextRouteStep(route, state.current, target, targetPoint, raceParameter, searchJunctions, state.upcoming);
        } while (ShiftRouteCurve(state.points, state.curve, state.rate, state.upcoming.position));
    }
    FollowCurvePosition(state.curve, state.rate, followHeight, verticalVelocity, state.gain, position);
}
}
