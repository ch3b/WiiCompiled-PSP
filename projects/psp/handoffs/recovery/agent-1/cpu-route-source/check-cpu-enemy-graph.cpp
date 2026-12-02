#include "CpuEnemyGraph.hh"

#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

using namespace Kinoko::System;

int main(int argc, char **argv) {
    assert(argc == 5);
    unsigned total = 0, forks = 0;
    for (int course = 1; course < argc; ++course) {
        std::ifstream input(argv[course], std::ios::binary);
        std::vector<char> bytes(std::istreambuf_iterator<char>(input), {});
        assert(bytes.size() > 16);
        const MapdataFileAccessor map(reinterpret_cast<const MapdataFileAccessor::SData*>(bytes.data()));
        const MapdataEnemyRouteProbe route(map);
        CpuEnemyGraph graph;
        assert(graph.load(route));
        for (unsigned group = 0; group < route.groupCount(); ++group) {
            const auto authored = route.group(group);
            assert(authored.settings[0] == 0 && authored.settings[1] == 0);
            for (unsigned i = 0; i < authored.count; ++i) {
                const auto point = authored.first + i;
                const auto actual = graph.next(point);
                if (i + 1 != authored.count) {
                    assert(actual.size() == 1 && actual.front() == point + 1);
                } else {
                    unsigned outgoing = 0;
                    for (auto link : authored.next) {
                        if (link == CpuInvalidPoint) break;
                        assert(outgoing < actual.size() && actual[outgoing++] == route.group(link).first);
                    }
                    assert(outgoing == actual.size());
                    forks += outgoing > 1;
                }
                assert(graph.nextPoint(point, unsigned(actual.size())) == CpuInvalidPoint);
                ++total;
            }
        }
        assert(graph.next(CpuInvalidPoint).empty());
        if (course == 1) {
            CpuRouteHistory history{};
            unsigned selections = 0;
            const auto chooseLast = [&](auto links) {
                ++selections;
                return links.size() - 1;
            };
            for (unsigned point = 0; point < 4; ++point) {
                history = AdvanceCpuRouteHistory(graph, history, point == 0, 0, false, chooseLast);
                assert(history.next == point + 1 && history.current == point &&
                        history.previous == (point == 0 ? 0 : point - 1));
            }
            assert(selections == 0);
            const auto fork = AdvanceCpuRouteHistory(graph, history, true, 16, false, chooseLast);
            history.next = 16;
            const auto first = AdvanceCpuRouteHistory(graph, history, false, 0, true, chooseLast);
            const auto initialize = AdvanceCpuRouteHistory(graph, history, true, 16, true, chooseLast);
            assert(selections == 2 && fork.next == 48 && first.next == 42 && initialize.next == 48);

            // Source 805174A8 picks the destination group's end for the selected orientation bit.
            const auto *section = reinterpret_cast<const char *>(map.findSection(0x454e5048));
            assert(section != nullptr);
            const auto settingsOffset = section - bytes.data() + 8 + 14;
            bytes[settingsOffset + 1] = static_cast<char>(1u << 7);
            assert(graph.load(route));
            assert(graph.nextPoint(16, 0) == 42 && graph.nextPoint(16, 1) == 54);
        }
    }
    std::printf("%u authored outgoing point lists, %u branch points, and the live Luigi history matched\n",
            total, forks);
}
