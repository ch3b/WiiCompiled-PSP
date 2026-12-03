#pragma once

#include "CpuDriveAction.hh"
#include "CpuRouteProgress.hh"

#include <cmath>

namespace Kinoko::System {

struct CpuRouteDriveRecord {
    EGG::Vector3f target;
    f32 steeringWeight;
    f32 headingWeight;
    f32 scale;
    CpuDriveChecks checks;
};

struct CpuRouteDriveInput {
    EGG::Vector3f target;
    bool currentlyDriving;
    f32 kartSpeed;
    f32 baseSpeed;
    f32 distanceToRoutePoint;
    f32 nextPointTurn;
    bool hasActivePoint;
    f32 pointDriveSteering;
};

// Source 8073B8E4. The three callbacks are the upcoming point's +32/+36/+40 predicates.
template<class Check32, class Check36, class Check40>
[[nodiscard]] bool CpuMayApproachDrift(f32 nextMeasure, Check32 check32, Check36 check36, Check40 check40) {
    constexpr f32 DirectApproachValue = 0.3f;
    return !check32() && !check36() &&
            (std::fabs(nextMeasure) >= DirectApproachValue || check40());
}

// Source 8073B988. Measure values come from the current and upcoming route points.
template<class Check32, class Check36, class Check40>
[[nodiscard]] bool CpuShouldReleaseDrift(bool activePoint, f32 currentMeasure, f32 nextMeasure,
        Check32 check32, Check36 check36, Check40 check40) {
    constexpr f32 ReleaseThreshold = 0.3f;
    if (!activePoint || check40()) {
        return false;
    }
    const f32 signedTurnProduct = currentMeasure * nextMeasure;
    if (std::fabs(nextMeasure) >= ReleaseThreshold || signedTurnProduct < 0.0f) {
        return true;
    }
    return check32() || check36();
}

// 8072A37C. These callbacks correspond to the source virtual route tests and
// are evaluated in the source order. Other states may already have set fields.
template<class Approach, class SetApproach, class Release, class NeedsThrottle>
void UpdateCpuRouteDriveRecord(CpuRouteDriveRecord &record, const CpuRouteDriveInput &in,
        Approach mayApproach, SetApproach setApproach, Release releaseDrift, NeedsThrottle needsThrottle) {
    constexpr f32 SteeringWeight = 0.04f;
    constexpr f32 HeadingWeight = 0.05f;
    constexpr f32 DriftApproachDistance = 5000.0f;
    constexpr f32 MinDriftSpeed = 0.55f;
    constexpr f32 DriveSteeringScale = 1.5f;
    constexpr f32 SteerInterpolation = 0.01f;
    constexpr f32 DefaultDriveSteering = 0.0f;

    record.target = in.target;
    record.steeringWeight = SteeringWeight * record.scale;
    record.headingWeight = HeadingWeight * record.scale;
    auto &checks = record.checks;
    if (in.currentlyDriving && mayApproach() && in.kartSpeed > MinDriftSpeed * in.baseSpeed &&
            in.distanceToRoutePoint < DriftApproachDistance) {
        if (setApproach(true)) {
            checks.startDrift = true;
            // 8072A468 takes the upcoming route profile's signed turn.
            checks.driftSteering = in.nextPointTurn > 0.0f ? -1.0f : 1.0f;
        }
    } else {
        setApproach(false);
    }
    if (in.hasActivePoint) {
        checks.driftSteeringOption = 1;
        checks.driveSteering = in.pointDriveSteering * DriveSteeringScale;
        if (releaseDrift()) {
            checks.endDrift = true;
            if (needsThrottle()) {
                checks.keepThrottleAtDriftEnd = true;
            }
        }
    }
    const f32 steeringDelta = DefaultDriveSteering - checks.driveSteering;
    checks.driveSteering += SteerInterpolation * steeringDelta;
}

// The normal GP point-profile vtable 808CB134 uses ENPT +18 at slots +32,
// +36 and +40 (8073EC48, 8073EC5C and 8073EC70).
[[nodiscard]] inline bool CpuGrandPrixMayApproachDrift(const CpuRouteProgress &route) {
    const auto flags = route.nextProfile.flags;
    return CpuMayApproachDrift(route.currentTurn, [&] { return flags == 1; },
            [&] { return flags == 2; }, [&] { return flags == 3; });
}

[[nodiscard]] inline bool CpuGrandPrixShouldReleaseDrift(const CpuRouteProgress &route) {
    const auto flags = route.currentProfile.flags;
    return CpuShouldReleaseDrift(route.activePoint, route.currentProfile.turn, route.nextProfile.turn,
            [&] { return flags == 1; }, [&] { return flags == 2; }, [&] { return flags == 3; });
}

template<class SetApproach>
void UpdateCpuGrandPrixDriveRecord(CpuRouteDriveRecord &record, const CpuRouteProgress &route,
        bool currentlyDriving, f32 speed, f32 baseSpeed, SetApproach setApproach) {
    const CpuRouteDriveInput in{route.target.position, currentlyDriving, speed, baseSpeed,
            route.distance, route.nextProfile.turn, route.activePoint, route.currentProfile.turn};
    UpdateCpuRouteDriveRecord(record, in, [&] { return CpuGrandPrixMayApproachDrift(route); },
            setApproach, [&] { return CpuGrandPrixShouldReleaseDrift(route); },
            [&] { return route.currentProfile.flags != 2; }); // +52 (8073ECAC)
}

} // namespace Kinoko::System
