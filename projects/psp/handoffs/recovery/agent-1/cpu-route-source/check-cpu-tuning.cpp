#include "CpuTuningSource.hh"

#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

static std::vector<std::uint8_t> Read(const char* file)
{
    std::ifstream input(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), {}};
}

int main(int argc, char** argv)
{
    assert(argc == 5);
    const auto speed = Read(argv[1]);
    const auto actions = Read(argv[2]);
    const auto expectedSpeed = Read(argv[3]);
    const auto expectedActions = Read(argv[4]);
    using Source = CpuTuningSource;
    assert(expectedSpeed.size() == Source::SpeedBytes);
    assert(expectedActions.size() == Source::ActionValues * Source::ActionSets);
    unsigned row = 0;
    for (unsigned series = 0; series < 4; ++series) {
        for (unsigned course = 0; course < Source::CourseCount; ++course) {
            for (unsigned engine = 0; engine < (series == 0 ? 4u : 3u); ++engine) {
                Source::Speed values{};
                assert(Source::ReadSpeed(speed, series, course, engine, values));
                assert(Source::SpeedIndex(series, course, engine) == row);
                for (unsigned i = 0; i < Source::SpeedComponents; ++i) {
                    const auto bits = std::bit_cast<std::uint32_t>(values[i]);
                    const unsigned start = (row * Source::SpeedComponents + i) * 4;
                    for (unsigned b = 0; b < 4; ++b) {
                        assert((bits >> (8 * b) & 255) == expectedSpeed[start + b]);
                    }
                }
                ++row;
            }
        }
    }
    for (unsigned set = 0; set < Source::ActionSets; ++set) {
        Source::Actions values{};
        assert(Source::ReadActions(actions, set, values));
        for (unsigned i = 0; i < values.size(); ++i) {
            assert(values[i] == expectedActions[set * values.size() + i]);
        }
    }
    Source::Speed none{};
    Source::Actions noActions{};
    assert(!Source::ReadSpeed(speed, 3, 32, 0, none));
    assert(!Source::ReadSpeed(speed, 1, 1, 3, none));
    assert(!Source::ReadActions(actions, 3, noActions));
    assert(!Source::ReadActions({}, 0, noActions));
    std::printf("%u source speed rows and %zu decoded action values matched\n", row, expectedActions.size());
}
