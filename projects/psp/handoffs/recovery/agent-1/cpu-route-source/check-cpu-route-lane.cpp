#include "CpuRouteLane.hh"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>

using Kinoko::System::CpuRouteLaneRacer;

static int SourceBin(float offset, float width) {
    return std::clamp(int(6.0f * (offset / width) - 0.5f) + 6, 0, 11);
}

static float SourceOffset(unsigned slot, std::uint8_t point, float offset, float width,
        std::span<const CpuRouteLaneRacer> racers) {
    constexpr std::array<int, 20> table{{2, -2, 3, -3, 1, -1, 4, -4, 5, -5,
            6, -6, 7, -7, 8, -8, 9, -9, 10, -10}};
    std::uint32_t slots = 0;
    unsigned current = 0xffffffff;
    for (const auto &other : racers) {
        if (other.point == point) {
            const unsigned bin = SourceBin(other.lateral, width);
            if (other.slot == slot) current = bin;
            else if (other.occupiesLane) slots |= 1u << bin;
        }
    }
    if (current < 12 && (slots & (1u << current))) {
        for (int step : table) {
            const unsigned candidate = std::clamp(int(current) + step, 0, 11);
            if ((slots & (1u << candidate)) == 0) {
                return width * ((0.5f + float(int(candidate) - 6)) / 6.0f);
            }
        }
    }
    return offset;
}

int main() {
    using Kinoko::System::CpuRouteLaneBin;
    using Kinoko::System::CpuSeparateRouteLane;
    // Sample an interior value for each fctiwz bin; the center bin spans zero.
    constexpr std::array factors{-1.25f, -0.83f, -0.66f, -0.5f, -0.33f, -0.16f,
            0.0f, 0.26f, 0.42f, 0.60f, 0.76f, 0.94f};
    constexpr std::uint8_t Point = 16;
    unsigned cases = 0;
    for (float width : {50.0f, 750.0f, 937.5f, 1000.0f}) {
        for (float self : factors) {
            for (unsigned mask = 0; mask < 4096; ++mask) {
                std::array<CpuRouteLaneRacer, 13> racers{};
                racers[0] = {10, Point, width * self, false};
                for (unsigned i = 0; i < factors.size(); ++i) {
                    const bool occupied = mask & (1u << i);
                    racers[i + 1] = {20 + i, std::uint8_t(occupied || (i & 1) ? Point : Point + 1),
                            width * factors[i], occupied || !(i & 1)};
                }
                const float lateral = width * self;
                assert(CpuSeparateRouteLane(10, Point, lateral, width, racers) ==
                        SourceOffset(10, Point, lateral, width, racers));
                ++cases;
            }
        }
    }
    assert(CpuRouteLaneBin(0.0f, 0.0f) == 0);
    assert(CpuRouteLaneBin(1.0f, 0.0f) == 0);
    assert(CpuRouteLaneBin(-1.0f, 0.0f) == 0);
    assert(CpuSeparateRouteLane(3, 17, 4.0f, 750.0f, {}) == 4.0f);
    std::printf("%u source lane occupancy comparisons plus empty and zero-width edges passed\n", cases);
}
