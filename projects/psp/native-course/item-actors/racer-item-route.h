#pragma once

#include "red-shell-route.h"

namespace KartItem {
struct RouteArea {
    unsigned index;
    uint8_t enemyPoint;
};

// 807B8A9C checks the current point, forward branches, then rear branches.
[[nodiscard]] inline bool AdvanceRacerRoute(const RouteData& route, Banana::Vector position,
                                           RedShell::RouteStep& sample)
{
    const auto origin = sample.point;
    if (origin == RouteData::PointLinks::NoPoint) return false;
    auto closest = origin;
    float best = RedShell::DistanceSquared(sample.position, position);
    const auto consider = [&](uint8_t point) {
        if (point == closest || point == RouteData::PointLinks::NoPoint) return;
        const float distance = RedShell::DistanceSquared(route.ReadPoint(point).position, position);
        if (distance < best) {
            best = distance;
            closest = point;
        }
    };
    const auto links = route.Links(origin);
    for (const bool forward : {true, false}) {
        const auto& edges = forward ? links.next : links.previous;
        const auto count = forward ? links.nextCount : links.previousCount;
        for (unsigned i = 0; i < count; ++i) {
            const auto neighbor = edges[i];
            consider(neighbor);
            const auto adjacent = route.Links(neighbor);
            for (unsigned j = 0; j < (forward ? adjacent.nextCount : adjacent.previousCount); ++j)
                consider(forward ? adjacent.next[j] : adjacent.previous[j]);
            for (unsigned j = 0; j < (forward ? adjacent.previousCount : adjacent.nextCount); ++j) {
                const auto peer = forward ? adjacent.previous[j] : adjacent.next[j];
                if (peer != origin) consider(peer);
            }
        }
    }
    if (closest == origin) return false;
    RedShell::SetRouteSample(route, closest, 1, sample);
    return true;
}

class RacerRouteAreas {
public:
    template <class FindArea, class EnemyPosition>
    bool Initialize(const RouteData& route, std::span<uint8_t> areaToPoint,
                    FindArea findArea, EnemyPosition enemyPosition)
    {
        areaToPoint_ = {};
        for (auto& point : areaToPoint) point = RouteData::PointLinks::NoPoint;
        for (unsigned p = 0; p < route.PointCount(); ++p) {
            const auto position = route.ReadPoint(p).position;
            const auto area = findArea(position);
            if (!area) continue;
            if (area->index >= areaToPoint.size()) return false;
            auto& selected = areaToPoint[area->index];
            if (selected == RouteData::PointLinks::NoPoint) {
                selected = static_cast<uint8_t>(p);
                continue;
            }
            const auto enemy = enemyPosition(area->enemyPoint);
            if (!enemy) return false;
            // 807B87CC retains the point closest to the AREA's ENPT reference.
            if (RedShell::DistanceSquared(position, *enemy) <
                RedShell::DistanceSquared(route.ReadPoint(selected).position, *enemy))
                selected = static_cast<uint8_t>(p);
        }
        areaToPoint_ = areaToPoint;
        return true;
    }

    void Sample(const RouteData& route, unsigned areaIndex, RedShell::RouteStep& sample) const
    {
        if (areaIndex >= areaToPoint_.size()) return;
        const auto point = areaToPoint_[areaIndex];
        if (point != RouteData::PointLinks::NoPoint)
            RedShell::SetRouteSample(route, point, 1, sample);
    }

private:
    std::span<const uint8_t> areaToPoint_;
};

template <size_t RacerCount>
class RacerRouteState {
public:
    void Reset(const RouteData& route)
    {
        const uint8_t start = route.GroupCount() ? 0 : RouteData::PointLinks::NoPoint;
        for (auto& sample : samples_) {
            sample = {};
            RedShell::SetRouteSample(route, start, 1, sample);
        }
    }

    void SetRespawnPoint(const RouteData& route, unsigned slot, uint8_t itemPoint)
    {
        RedShell::SetRouteSample(route, itemPoint, 1, samples_[slot]);
    }

    void Step(const RouteData& route, unsigned slot, Banana::Vector position, unsigned area,
              const RacerRouteAreas& areaMap)
    {
        auto& sample = samples_[slot];
        areaMap.Sample(route, area, sample);
        (void)AdvanceRacerRoute(route, position, sample);
    }

    [[nodiscard]] const RedShell::RouteStep& Sample(unsigned slot) const { return samples_[slot]; }

private:
    std::array<RedShell::RouteStep, RacerCount> samples_{};
};
}
