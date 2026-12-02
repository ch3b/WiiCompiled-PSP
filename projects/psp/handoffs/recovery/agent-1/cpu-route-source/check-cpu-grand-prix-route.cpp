#include "CpuGrandPrixRoute.hh"

#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

using namespace Kinoko;
using namespace Kinoko::System;

int main(int argc, char **argv) {
    assert(argc == 5);
    constexpr EGG::Vector3f worldUp{0.0f, 1.0f, 0.0f};
    constexpr std::array seeds{0u, 1u, 0x12345678u, 0xffffffffu};
    unsigned checked = 0, checkedForks = 0, initialized = 0;
    for (int course = 1; course < argc; ++course) {
        std::ifstream input(argv[course], std::ios::binary);
        const std::vector<char> bytes(std::istreambuf_iterator<char>(input), {});
        assert(bytes.size() > 16);
        const MapdataFileAccessor map(reinterpret_cast<const MapdataFileAccessor::SData *>(bytes.data()));
        const MapdataEnemyRouteProbe points(map);
        const auto read = [&](u8 id) { return points.point(id); };
        CpuEnemyGraph graph;
        assert(graph.load(points));
        for (bool allowLane : {false, true}) {
            for (const auto seed : seeds) {
                const CpuGrandPrixRouteTuning tuning{};
                CpuGrandPrixRouteStrategy strategy{{}, 0.0f, true};
                CpuRouteProgress route{};
                route.turnBias = -1.0f;
                route.lateralAdjustment = 10.0f;
                Random rng(seed);
                unsigned calls = 0;
                assert(graph.next(0).size() == 1);
                InitializeCpuGrandPrixRoute(strategy, route, 0, 0.0f, allowLane,
                        graph, tuning, worldUp, rng, read, [&](u8 point, f32 lateral, f32) {
                            assert(point == 0);
                            ++calls;
                            return lateral;
                        });
                const auto state = 0x690379b2b2e3d431ULL * seed + 0x508ebd;
                assert(rng.state() == state && calls == unsigned(allowLane));
                assert(strategy.history.current == 0 && strategy.history.previous == 0 &&
                        strategy.history.secondPrevious == 0 && strategy.history.thirdPrevious == 0);
                assert(route.target.nextPoint == graph.next(0).front() &&
                        route.target.position.y == read(0).position.y);
                assert(route.currentTurn == 0.0f && route.lateralAdjustment == 0.0f);
                ++initialized;
            }
        }
        for (unsigned previous = 0; previous < points.pointCount(); ++previous) {
            const auto first = graph.next(previous);
            assert(!first.empty());
            const auto current = first.front();
            const auto links = graph.next(current);
            assert(!links.empty());
            for (bool forceFirst : {false, true}) {
                for (bool midpoint : {false, true}) {
                    for (bool useLane : {false, true}) {
                        for (auto seed : seeds) {
                            const CpuGrandPrixRouteTuning tuning{50.0f, 100.0f, midpoint, true};
                            CpuGrandPrixRouteStrategy strategy{
                                {current, static_cast<u8>(previous), 0, 0, 0}, 0.0f, useLane,
                            };
                            CpuRouteProgress route{};
                            const auto kart = read(previous).position;
                            route.target = {kart, current, static_cast<u8>(previous), 0};
                            route.currentTurn = 0.25f;
                            route.turnBias = -0.3f;
                            route.nearDistance = 1000.0f;
                            route.nextNearDistance = 500.0f;
                            route.lateral = useLane ? 50.0f : -150.0f;
                            route.firstLinkOnly = forceFirst;
                            const f32 oldLateral = route.lateral;
                            std::uint64_t state = seed;
                            const auto draw = [&]() {
                                state = 0x690379b2b2e3d431ULL * state + 0x508ebd;
                                return state >> 32;
                            };
                            auto expectedNext = links.front();
                            if (!forceFirst && links.size() > 1) {
                                std::vector<u8> ordinary;
                                for (const auto link : links) {
                                    const auto settings = read(link).settings;
                                    if (settings[0] != 0 || settings[1] != 1) {
                                        ordinary.push_back(link);
                                    }
                                }
                                const auto ordinal = midpoint ? ordinary.size() / 2 :
                                        (draw() * ordinary.size()) >> 32;
                                if (!ordinary.empty()) expectedNext = ordinary[ordinal];
                                ++checkedForks;
                            }
                            const f32 width = 50.0f * read(current).radius;
                            const f32 roll = midpoint ? 100.0f : (f32(draw()) * 0x1p-32f) * 200.0f;
                            const f32 expectedOffset = std::clamp(
                                    oldLateral + (std::floor(roll) - 100.0f), -width, width);
                            Random rng(seed);
                            unsigned callbacks = 0;
                            UpdateCpuGrandPrixRoute(strategy, route, kart, graph, tuning,
                                    worldUp, rng, read, [&](u8 point, f32 lateral, f32 halfWidth) {
                                        assert(point == current && halfWidth == width);
                                        assert(lateral == expectedOffset && rng.state() == state);
                                        ++callbacks;
                                        return width + 20.0f;
                                    });
                            assert(callbacks == unsigned(useLane) && rng.state() == state);
                            assert(strategy.width == width);
                            assert(strategy.history.next == expectedNext && strategy.history.current == current &&
                                    strategy.history.previous == previous && strategy.history.secondPrevious == 0);
                            assert(route.activePoint && route.mode == 1 && route.nearDistance == 500.0f);
                            assert(route.target.nextPoint == expectedNext && route.target.currentPoint == current &&
                                    route.target.previousPoint == previous);
                            assert(route.lateral == (useLane ? width : expectedOffset));
                            assert(route.target.position.y == read(current).position.y);
                            assert(route.currentProfile.turn == 0.25f && route.nextProfile.turn == route.currentTurn);
                            ++checked;
                        }
                    }
                }
            }
        }
    }
    std::printf("%u authored GP starts and %u transitions passed, including %u fork selections and the native RNG order\n",
            initialized, checked, checkedForks);
}
