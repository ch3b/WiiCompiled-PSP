#pragma once

#include "CpuRouteBranchChoice.hh"
#include "CpuRouteLateralTarget.hh"
#include "CpuRouteProgress.hh"

namespace Kinoko::System {

struct CpuGrandPrixRouteTuning {
    // 8073C54C writes 50.0 to 808CB044. 808CB048 supplies the spread.
    f32 widthMultiplier = 50.0f;
    f32 lateralSpread = 100.0f;
    bool useMiddleSelection = false;
    bool separateLanes = true;
};

struct CpuGrandPrixRouteStrategy {
    CpuRouteHistory history;
    f32 width;
    bool hasLaneOccupancy;
};

// 8073C858 / 8073CF00. LaneOffset is the native binding of 8073C394.
template <class ReadPoint, class LaneOffset>
void UpdateCpuGrandPrixRouteTarget(CpuGrandPrixRouteStrategy &strategy, CpuRouteProgress &route,
        const CpuGrandPrixRouteTuning &tuning, f32 turnBias, bool allowLaneAdjustment,
        const EGG::Vector3f &worldUp, Random &raceRandom, ReadPoint readPoint,
        LaneOffset laneOffset) {
    const auto &history = strategy.history;
    const f32 range = 2.0f * tuning.lateralSpread;
    const f32 roll = tuning.useMiddleSelection ? 0.5f * range : raceRandom.getF32(range);
    // The supplied Grand Prix spread is positive and lies within the source's
    // unsigned truncation range (80021478).
    const f32 delta = static_cast<f32>(static_cast<u32>(roll)) - tuning.lateralSpread;
    const auto current = readPoint(history.current);
    strategy.width = tuning.widthMultiplier * current.radius;
    const auto width = strategy.width;
    route.lateral = std::clamp(route.lateral + delta, -width, width);
    if (strategy.hasLaneOccupancy && tuning.separateLanes && allowLaneAdjustment) {
        route.lateral = std::clamp(laneOffset(history.current, route.lateral, width), -width, width);
    }
    const auto next = readPoint(history.next);
    route.currentTurn = history.previous == history.current || history.next == history.current
            ? 0.0f
            : CpuRouteCornerTurn(readPoint(history.previous).position, current.position,
                    next.position, worldUp);
    route.target = {
        CpuRouteLateralTarget(current.position, next.position, worldUp, route.currentTurn,
                width, route.lateral, turnBias),
        history.next,
        history.current,
        history.previous,
    };
}

// 8073C644 initializes the five point indices and rolls once from the supplied
// initial lateral value. The initial target has zero turn bias.
template <class ReadPoint, class LaneOffset>
void InitializeCpuGrandPrixRoute(CpuGrandPrixRouteStrategy &strategy, CpuRouteProgress &route,
        u8 startPoint, f32 initialLateral, bool allowLaneAdjustment, const CpuEnemyGraph &graph,
        const CpuGrandPrixRouteTuning &tuning, const EGG::Vector3f &worldUp,
        Random &raceRandom, ReadPoint readPoint, LaneOffset laneOffset) {
    strategy.history = AdvanceCpuRouteHistory(graph, {}, true, startPoint, false, [&](auto links) {
        return ChooseCpuRouteBranch(links, startPoint, false, true,
                tuning.useMiddleSelection, raceRandom, readPoint);
    });
    route.lateral = initialLateral;
    route.lateralAdjustment = 0.0f;
    UpdateCpuGrandPrixRouteTarget(strategy, route, tuning, 0.0f, allowLaneAdjustment,
            worldUp, raceRandom, readPoint, laneOffset);
}

// 8073CD3C chooses the next point before drawing the lateral random value.
template <class ReadPoint, class LaneOffset>
void AdvanceCpuGrandPrixRoute(CpuGrandPrixRouteStrategy &strategy, CpuRouteProgress &route,
        const CpuEnemyGraph &graph, const CpuGrandPrixRouteTuning &tuning,
        const EGG::Vector3f &worldUp, Random &raceRandom, ReadPoint readPoint,
        LaneOffset laneOffset) {
    const auto old = strategy.history;
    strategy.history = AdvanceCpuRouteHistory(graph, old, false, 0, route.firstLinkOnly, [&](auto links) {
        return ChooseCpuRouteBranch(links, old.current, route.avoidPrevious,
                !route.branchSetting, tuning.useMiddleSelection, raceRandom, readPoint);
    });
    UpdateCpuGrandPrixRouteTarget(strategy, route, tuning, route.turnBias, true,
            worldUp, raceRandom, readPoint, laneOffset);
}

template <class ReadPoint, class LaneOffset>
void UpdateCpuGrandPrixRoute(CpuGrandPrixRouteStrategy &strategy, CpuRouteProgress &route,
        const EGG::Vector3f &kartPosition, const CpuEnemyGraph &graph,
        const CpuGrandPrixRouteTuning &tuning, const EGG::Vector3f &worldUp,
        Random &raceRandom, ReadPoint readPoint, LaneOffset laneOffset) {
    UpdateCpuRouteProgress(route, kartPosition, readPoint, [&](auto &progress, const auto &) {
        AdvanceCpuGrandPrixRoute(strategy, progress, graph, tuning, worldUp, raceRandom,
                readPoint, laneOffset);
    });
}

} // namespace Kinoko::System
