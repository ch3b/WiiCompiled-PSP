#include "CpuRouteBranchChoice.hh"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstdio>

using namespace Kinoko::System;

int main() {
    auto count = 0u;
    for (unsigned length = 0; length <= 6; ++length) {
        std::array<std::uint8_t, 6> links{9, 13, 33, 7, 19, 24};
        for (unsigned mask = 0; mask < (1u << length); ++mask) {
            for (unsigned previous = 0; previous <= length; ++previous) {
                for (bool skipPrevious : {false, true}) {
                    for (bool ignorePreferred : {false, true}) {
                        for (bool midpoint : {false, true}) {
                            constexpr std::array seeds{0u, 1u, 0x12345678u, 0xffffffffu};
                            for (unsigned seed : seeds) {
                                Random rng(seed);
                                const auto previousPoint = previous == length ? CpuInvalidPoint : links[previous];
                                unsigned pointReads = 0;
                                const auto got = ChooseCpuRouteBranch({links.data(), length}, previousPoint,
                                        skipPrevious, ignorePreferred, midpoint, rng, [&](unsigned pointId) {
                                    const auto i = std::find(links.begin(), links.end(), pointId) - links.begin();
                                    assert(i < length);
                                    ++pointReads;
                                    MapdataEnemyRouteProbe::Point point{};
                                    point.settings[1] = (mask >> i) & 1;
                                    return point;
                                });

                                unsigned ordinal = 0;
                                unsigned expected = 0;
                                std::uint64_t state = seed;
                                if (length != 1) {
                                    unsigned eligible = (1u << length) - 1;
                                    if (skipPrevious) eligible &= ~(1u << previous);
                                    const unsigned preferred = eligible & mask;
                                    const unsigned ordinary = eligible & ~mask;
                                    const unsigned picked = preferred && !ignorePreferred ? preferred : ordinary;
                                    const auto range = unsigned(std::popcount(picked));
                                    if (midpoint) {
                                        ordinal = range / 2;
                                    } else {
                                        state = 0x690379b2b2e3d431ULL * seed + 0x508ebd;
                                        ordinal = ((state >> 32) * range) >> 32;
                                    }
                                    if (picked != 0) {
                                        unsigned bits = picked;
                                        while (ordinal--) bits &= bits - 1;
                                        expected = std::countr_zero(bits);
                                    }
                                }
                                assert(got == expected);
                                assert(rng.state() == state);
                                assert(pointReads == (length == 1 ? 0 : length));
                                ++count;
                            }
                        }
                    }
                }
            }
        }
    }
    std::printf("%u original route-choice cases matched preferences, reverse avoidance and native race RNG state\n",
            count);
}
