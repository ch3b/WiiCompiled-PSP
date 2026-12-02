#include "CpuRouteBranchChoice.hh"

unsigned ChooseRouteBranch(const Kinoko::System::CpuEnemyGraph &graph,
        const Kinoko::System::MapdataEnemyRouteProbe &map, Kinoko::System::Random &raceRandom,
        std::uint8_t point, std::uint8_t previous, bool avoidPrevious, bool ignorePreferred, bool useMiddle) {
    return Kinoko::System::ChooseCpuRouteBranch(graph.next(point), previous, avoidPrevious,
            ignorePreferred, useMiddle, raceRandom, [&](auto next) { return map.point(next); });
}
