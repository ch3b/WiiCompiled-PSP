#pragma once

#include "MapdataEnemyRouteProbe.hh"

#include <array>
#include <cstdint>
#include <span>

namespace Kinoko::System {

constexpr std::uint8_t CpuInvalidPoint = 0xff;

class CpuEnemyGraph {
public:
    // 80516D74 constructs these outgoing lists from ENPH for ordinary races.
    // 80517590 and 8051760C read the ordered link and link count.
    [[nodiscard]] bool load(const MapdataEnemyRouteProbe &map) {
        const auto count = map.pointCount();
        if (count == 0 || count > rows_.size() || map.groupCount() == 0 ||
                map.groupCount() > CpuInvalidPoint) {
            return false;
        }
        std::array<Row, CpuInvalidPoint> seen{};
        std::array<bool, CpuInvalidPoint> assigned{};
        for (unsigned groupId = 0; groupId < map.groupCount(); ++groupId) {
            const auto group = map.group(groupId);
            if (!validGroup(group, count)) {
                return false;
            }
            for (unsigned point = group.first; point < unsigned(group.first) + group.count; ++point) {
                auto &row = seen[point];
                if (assigned[point]) {
                    return false;
                }
                assigned[point] = true;
                if (point + 1 < unsigned(group.first) + group.count) {
                    row.links[0] = static_cast<std::uint8_t>(point + 1);
                    row.count = 1;
                    continue;
                }
                for (auto link : group.next) {
                    row.count += link != CpuInvalidPoint;
                }
                const unsigned reversal = (unsigned(group.settings[0]) << 8) | group.settings[1];
                unsigned added = 0;
                for (unsigned slot = 0; slot < row.count; ++slot) {
                    const auto link = group.next[slot];
                    if (link == CpuInvalidPoint) {
                        continue;
                    }
                    if (link >= map.groupCount()) {
                        return false;
                    }
                    const auto next = map.group(link);
                    if (!validGroup(next, count)) {
                        return false;
                    }
                    const bool enterEnd = reversal & (1u << (6 + added));
                    row.links[added++] = enterEnd ? next.first + next.count - 1 : next.first;
                }
            }
        }
        rows_ = seen;
        count_ = count;
        return true;
    }

    [[nodiscard]] std::span<const std::uint8_t> next(std::uint8_t point) const {
        if (point >= count_) {
            return {};
        }
        return {rows_[point].links.data(), rows_[point].count};
    }

    [[nodiscard]] std::uint8_t nextPoint(std::uint8_t point, unsigned selection) const {
        const auto links = next(point);
        return selection < links.size() ? links[selection] : CpuInvalidPoint;
    }

private:
    struct Row {
        std::array<std::uint8_t, 6> links{
            CpuInvalidPoint, CpuInvalidPoint, CpuInvalidPoint,
            CpuInvalidPoint, CpuInvalidPoint, CpuInvalidPoint,
        };
        std::uint8_t count = 0;
    };

    static bool validGroup(const MapdataEnemyRouteProbe::Group &group, unsigned pointCount) {
        return group.count != 0 && unsigned(group.first) + group.count <= pointCount;
    }

    std::array<Row, CpuInvalidPoint> rows_{};
    unsigned count_ = 0;
};

struct CpuRouteHistory {
    std::uint8_t next;
    std::uint8_t current;
    std::uint8_t previous;
    std::uint8_t secondPrevious;
    std::uint8_t thirdPrevious;
};

// 8073CD3C keeps five point indices. Its virtual callback chooses only among actual outgoing links.
template <class ChooseLink>
[[nodiscard]] inline CpuRouteHistory AdvanceCpuRouteHistory(const CpuEnemyGraph &graph,
        const CpuRouteHistory &old, bool initialize, std::uint8_t startPoint,
        bool firstLinkOnly, ChooseLink chooseLink) {
    const auto point = initialize ? startPoint : old.next;
    const auto candidates = graph.next(point);
    const unsigned selection = (initialize || !firstLinkOnly) && candidates.size() > 1 ? chooseLink(candidates) : 0;
    const auto next = graph.nextPoint(point, selection);
    if (initialize) {
        return {next, point, point, point, point};
    }
    return {next, point, old.current, old.previous, old.secondPrevious};
}

} // namespace Kinoko::System
