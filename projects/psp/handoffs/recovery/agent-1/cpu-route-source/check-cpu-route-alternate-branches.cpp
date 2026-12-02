#include "CpuRouteBranchChoice.hh"

#include <algorithm>
#include <cassert>
#include <cstdio>

using namespace Kinoko::System;

unsigned VerifyAlternateBranches() {
    constexpr std::array<std::uint8_t, 6> links{9, 21, 13, 9, 51, 7};
    constexpr std::array<std::int32_t, 7> values{
        INT32_MIN, -5, -1, 0, 7, 13, INT32_MAX,
    };
    constexpr std::array<std::uint32_t, 4> seeds{0, 1, 0x12345678, 0xffffffff};
    constexpr auto point = std::uint8_t(17);
    unsigned cases = 0;
    for (unsigned length = 0; length <= links.size(); ++length) {
        const std::span<const std::uint8_t> choices{links.data(), length};
        for (auto previous : std::array<std::uint8_t, 6>{7, 9, 13, 21, 51, 255}) {
            for (bool avoid : {false, true}) {
                std::array<unsigned, links.size()> order{};
                unsigned eligible = 0;
                for (unsigned i = 0; i < length; ++i) {
                    if (!(avoid && links[i] == previous)) {
                        order[eligible++] = i;
                    }
                }
                for (bool midpoint : {false, true}) {
                    for (std::uint32_t seed : seeds) {
                        Random rng(seed);
                        const auto state = midpoint ? seed :
                                0x690379b2b2e3d431ULL * seed + 0x508ebd;
                        const auto ordinal = midpoint ? eligible / 2 :
                                ((state >> 32) * eligible) >> 32;
                        assert(ChooseRandomCpuRouteBranch(choices, previous, avoid, midpoint, rng) ==
                                (eligible ? order[ordinal] : 0));
                        assert(rng.state() == state);
                        ++cases;
                    }
                }
                unsigned patterns = 1;
                for (unsigned i = 0; i < length; ++i) {
                    patterns *= values.size();
                }
                for (unsigned pattern = 0; pattern < patterns; ++pattern) {
                    std::array<std::int32_t, 256> scores{};
                    unsigned remaining = pattern;
                    for (const auto candidate : choices) {
                        scores[candidate] = values[remaining % values.size()];
                        remaining /= values.size();
                    }
                    for (bool high : {false, true}) {
                        const auto preference = high ? CpuRouteBranchScore::Highest :
                                CpuRouteBranchScore::Lowest;
                        const auto better = [&](unsigned first, unsigned second) {
                            const auto left = scores[links[first]];
                            const auto right = scores[links[second]];
                            return high ? left > right : left < right;
                        };
                        const auto end = order.begin() + eligible;
                        const auto selected = std::min_element(order.begin(), end, better);
                        unsigned expected = 0;
                        if (selected != end) {
                            const auto score = scores[links[*selected]];
                            if (high ? score > -1 : score < INT32_MAX) {
                                expected = *selected;
                            }
                        }
                        unsigned reads = 0;
                        const auto result = ChooseScoredCpuRouteBranch(choices, point, previous,
                                avoid, preference, [&](auto source, auto destination) {
                                    assert(source == point);
                                    assert(destination == links[order[reads++]]);
                                    return scores[destination];
                                });
                        assert(result == expected && reads == eligible);
                        ++cases;
                    }
                }
            }
        }
    }
    return cases;
}

int main() {
    std::printf("%u alternate CPU route choice cases matched source filters and score/RNG order\n",
            VerifyAlternateBranches());
}
