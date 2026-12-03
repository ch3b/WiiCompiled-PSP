#pragma once

#include "CpuEnemyGraph.hh"

#include <game/system/Random.hh>

#include <limits>

namespace Kinoko::System {

// 8073D37C/8073D3B4: a previous target may exclude its return link. Setting
// 1 in the selected ENPT point is preferred when that filtering mode is active.
template <class ReadPoint>
[[nodiscard]] inline unsigned ChooseCpuRouteBranch(std::span<const std::uint8_t> links,
        std::uint8_t previousPoint, bool avoidPrevious, bool ignorePreferred,
        bool useMiddleSelection, Random &raceRandom, ReadPoint readPoint) {
    if (links.size() == 1) {
        return 0;
    }

    std::array<std::uint8_t, 6> category{};
    unsigned preferred = 0;
    unsigned ordinary = 0;
    for (unsigned i = 0; i < links.size(); ++i) {
        const auto point = readPoint(links[i]);
        constexpr std::uint8_t PreferredSetting = 1;
        const bool isPreferred = point.settings[0] == 0 && point.settings[1] == PreferredSetting;
        if (avoidPrevious && links[i] == previousPoint) {
            category[i] = 2;
        } else if (isPreferred) {
            category[i] = 1;
            ++preferred;
        } else {
            ++ordinary;
        }
    }
    const bool selectPreferred = preferred != 0 && !ignorePreferred;
    const unsigned range = selectPreferred ? preferred : ordinary;
    // 80739944 advances the existing race RNG even for a zero-length range.
    unsigned ordinal = useMiddleSelection ? range / 2 : raceRandom.getU32(range);
    for (unsigned i = 0; i < links.size(); ++i) {
        if (category[i] == unsigned(selectPreferred)) {
            if (ordinal == 0) {
                return i;
            }
            --ordinal;
        }
    }
    return 0;
}

enum class CpuRouteBranchScore {
    Highest,
    Lowest,
};

// 8073E1CC chooses an ordinal over non-returning links without reading ENPT
// preferences. 80739944 advances the race RNG even when there are no choices.
[[nodiscard]] inline unsigned ChooseRandomCpuRouteBranch(std::span<const std::uint8_t> links,
        std::uint8_t previousPoint, bool avoidPrevious, bool useMiddleSelection,
        Random &raceRandom) {
    unsigned eligible = 0;
    for (const auto point : links) {
        eligible += !avoidPrevious || point != previousPoint;
    }
    unsigned ordinal = useMiddleSelection ? eligible / 2 : raceRandom.getU32(eligible);
    for (unsigned i = 0; i < links.size(); ++i) {
        if (!avoidPrevious || links[i] != previousPoint) {
            if (ordinal == 0) {
                return i;
            }
            --ordinal;
        }
    }
    return 0;
}

// 8073E51C and 8073E5D0 compare signed scores and keep the first strict
// improvement. The absent score table contributes zero for eligible links.
template <class ReadScore>
[[nodiscard]] inline unsigned ChooseScoredCpuRouteBranch(std::span<const std::uint8_t> links,
        std::uint8_t currentPoint, std::uint8_t previousPoint, bool avoidPrevious,
        CpuRouteBranchScore order, ReadScore readScore) {
    const bool highest = order == CpuRouteBranchScore::Highest;
    auto bestScore = highest ? -1 : std::numeric_limits<std::int32_t>::max();
    unsigned best = 0;
    for (unsigned i = 0; i < links.size(); ++i) {
        if (avoidPrevious && links[i] == previousPoint) {
            continue;
        }
        const std::int32_t score = readScore(currentPoint, links[i]);
        if (highest ? score > bestScore : score < bestScore) {
            bestScore = score;
            best = i;
        }
    }
    return best;
}

} // namespace Kinoko::System
