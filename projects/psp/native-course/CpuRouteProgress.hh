#pragma once

#include "CpuRouteTargetGate.hh"
#include "MapdataEnemyRouteProbe.hh"

namespace Kinoko::System {

struct CpuRoutePointProfile {
    u16 setting;
    u8 flags;
    u8 action;
    f32 turn;
};

struct CpuRouteProgress {
    CpuRouteTarget target;
    CpuRoutePointProfile currentProfile;
    CpuRoutePointProfile nextProfile;
    unsigned mode;
    unsigned defaultMode;
    unsigned activeMode;
    f32 nearDistance;
    f32 nextNearDistance;
    f32 turnBias;
    f32 currentTurn;
    f32 lateral;
    f32 lateralAdjustment;
    f32 distance;
    bool activePoint;
    bool updating;
    bool branchSetting;
    bool avoidPrevious;
    bool firstLinkOnly;
};

// 8073EB8C copies the ENPT settings. The caller takes turn from the route
// strategy immediately before or after its history update, respectively.
[[nodiscard]] inline CpuRoutePointProfile ReadCpuRoutePointProfile(
        const MapdataEnemyRouteProbe::Point &point, f32 turn) {
    return {
        static_cast<u16>((unsigned(point.settings[0]) << 8) | point.settings[1]),
        point.settings[2],
        point.settings[3],
        turn,
    };
}

// 8073B690 -> 8073BD50 -> 8073C110, for an initialized driving route.
// The strategy's +16 method (8073C9B8) returns immediately. Advance is 8073CD3C
// and receives the selection flags after the current profile is refreshed.
template <class ReadPoint, class Advance>
void UpdateCpuRouteProgress(CpuRouteProgress &route, const EGG::Vector3f &kartPosition,
        ReadPoint readPoint, Advance advance) {
    route.updating = true;
    route.activePoint = false;
    route.distance = (route.target.position - kartPosition).length();
    const auto readPosition = [&](u8 id) { return readPoint(id).position; };
    if (!CpuKeepRouteTarget(route.target, route.mode, route.distance, route.nearDistance,
                kartPosition, readPosition)) {
        return;
    }

    route.nearDistance = route.nextNearDistance;
    route.lateralAdjustment = 0.0f;
    route.mode = 1;
    route.currentProfile = ReadCpuRoutePointProfile(
            readPoint(route.target.currentPoint), route.currentTurn);
    route.activeMode = route.mode;
    advance(route, kartPosition);
    route.nextProfile = ReadCpuRoutePointProfile(
            readPoint(route.target.currentPoint), route.currentTurn);
    route.distance = (route.target.position - kartPosition).length();
    route.activePoint = true;
}

} // namespace Kinoko::System
