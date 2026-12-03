#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <limits>
#include <span>

namespace Kinoko::System {

struct CpuRouteLaneRacer {
    unsigned slot;
    std::uint8_t point;
    float lateral;
    bool occupiesLane;
};

// The source uses fctiwz before a wrapping integer add, then clamps to [0, 11].
[[nodiscard]] inline int CpuRouteLaneBin(float lateral, float width) {
    const float scaled = 6.0f * (lateral / width) - 0.5f;
    std::int32_t truncated = std::numeric_limits<std::int32_t>::min();
    if (scaled >= 0x1p31f) {
        truncated = std::numeric_limits<std::int32_t>::max();
    } else if (scaled > -0x1p31f) {
        truncated = static_cast<std::int32_t>(scaled);
    }
    const auto biased = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(truncated) + 6u);
    return std::clamp<std::int32_t>(biased, 0, 11);
}

// Source 8073C394. It only searches for another bin when its current bin is
// occupied by an enabled CPU targeting the same authored point.
[[nodiscard]] inline float CpuSeparateRouteLane(unsigned slot, std::uint8_t point, float lateral,
        float width, std::span<const CpuRouteLaneRacer> racers) {
    constexpr std::array Offsets{2, -2, 3, -3, 1, -1, 4, -4, 5, -5,
            6, -6, 7, -7, 8, -8, 9, -9, 10, -10};
    std::array<bool, 12> occupied{};
    int ownBin = -1;
    for (const auto &racer : racers) {
        if (racer.point != point) {
            continue;
        }
        const int bin = CpuRouteLaneBin(racer.lateral, width);
        if (racer.slot == slot) {
            ownBin = bin;
        } else if (racer.occupiesLane) {
            occupied[bin] = true;
        }
    }
    if (ownBin < 0 || !occupied[ownBin]) {
        return lateral;
    }
    for (const int delta : Offsets) {
        const int bin = std::clamp(ownBin + delta, 0, 11);
        if (!occupied[bin]) {
            return width * ((float(bin - 6) + 0.5f) / 6.0f);
        }
    }
    return lateral;
}

} // namespace Kinoko::System
