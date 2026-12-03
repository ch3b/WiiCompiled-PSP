#pragma once

#include "CpuGrandPrixRoute.hh"
#include "CpuRouteDrivePolicy.hh"

namespace Kinoko::System {

// 8073078C clears its action record and sets scale to one before the
// 8072A37C route policy.
template<class PointReader, class LaneOffset, class ApproachGate>
[[nodiscard]] CpuRouteDriveRecord BuildCpuGrandPrixDecision(CpuGrandPrixRouteStrategy &strategy,
        CpuRouteProgress &route, const CpuEnemyGraph &graph, const CpuGrandPrixRouteTuning &tuning,
        const EGG::Vector3f &position, const EGG::Vector3f &worldUp, bool driving,
        f32 speed, f32 baseSpeed, Random &random,
        PointReader readPoint, LaneOffset laneOffset, ApproachGate approachGate) {
    UpdateCpuGrandPrixRoute(strategy, route, position, graph, tuning, worldUp, random,
            readPoint, laneOffset);
    CpuRouteDriveRecord record{};
    record.scale = 1.0f;
    UpdateCpuGrandPrixDriveRecord(record, route, driving, speed, baseSpeed,
            approachGate);
    return record;
}

} // namespace Kinoko::System
