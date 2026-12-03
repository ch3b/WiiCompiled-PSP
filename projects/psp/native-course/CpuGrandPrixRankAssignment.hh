#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace Kinoko::System {

struct CpuTargetRankGroup {
    unsigned count;
    unsigned firstRank;
};

// 80741A10 selects the three counts from StaticR.rel 808A2924.
// The member selectors fill the groups before rank assignment.
[[nodiscard]] constexpr std::array<CpuTargetRankGroup, 3> CpuTargetRankGroupLayout(
        unsigned playerCount, unsigned nonCpuCount) {
    constexpr unsigned Counts[][3] = {
        {0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {1, 1, 1}, {2, 1, 1},
        {2, 2, 1}, {2, 2, 2}, {3, 2, 2}, {3, 3, 2}, {3, 3, 3},
        {3, 4, 3}, {3, 5, 3}, {3, 6, 3},
    };
    const unsigned cpuCount = playerCount > nonCpuCount ? playerCount - nonCpuCount : 0;
    const auto &counts = Counts[cpuCount < 12 ? cpuCount : 12];
    return {{{counts[0], 1}, {counts[1], counts[0] + 1},
            {counts[2], counts[0] + counts[1] + 1}}};
}

// 80741980 and the calls at 807415F4/80741614 select by race
// position only on the opening course of the Grand Prix.
[[nodiscard]] constexpr bool CpuGpSelectByRacePosition(unsigned courseInCup) {
    return courseInCup == 0;
}

struct CpuTargetRankCandidate {
    unsigned racerId;
    int scenarioGroup;
    bool assigned;
    unsigned racePlayerValue;
    unsigned scenarioScore;
};

enum class CpuRankMemberSelection { LowestRaceValue, HighestScenarioScore, RandomUnassigned };

// 807421FC, 807422CC and 80742398 scan the same ordered CPU actor list.
// A negative scenarioGroup uses the source's unfiltered GP selection path.
template <typename Random>
[[nodiscard]] const CpuTargetRankCandidate *SelectCpuRankMember(
        std::span<const CpuTargetRankCandidate> candidates, CpuRankMemberSelection selection,
        int scenarioGroup, bool useMidpoint, Random &raceRandom) {
    const auto eligible = [scenarioGroup](const CpuTargetRankCandidate &candidate) {
        return !candidate.assigned &&
                (scenarioGroup < 0 || candidate.scenarioGroup == scenarioGroup);
    };

    if (selection == CpuRankMemberSelection::RandomUnassigned) {
        unsigned count = 0;
        for (const auto &candidate : candidates) count += eligible(candidate);
        if (count == 0) return nullptr;
        unsigned index = useMidpoint ? count / 2 : raceRandom.getU32(count);
        for (const auto &candidate : candidates) {
            if (eligible(candidate) && index-- == 0) return &candidate;
        }
        return nullptr;
    }

    const auto *selected = static_cast<const CpuTargetRankCandidate *>(nullptr);
    if (selection == CpuRankMemberSelection::LowestRaceValue) {
        unsigned best = 99;
        for (const auto &candidate : candidates) {
            if (!eligible(candidate) || candidate.racePlayerValue >= best) continue;
            selected = &candidate;
            best = candidate.racePlayerValue;
        }
    } else {
        int best = -1;
        for (const auto &candidate : candidates) {
            const auto score = static_cast<int>(candidate.scenarioScore);
            if (!eligible(candidate) || score <= best) continue;
            selected = &candidate;
            best = score;
        }
    }
    return selected;
}

// 8073F848, 8074B8A4 and 8074B9A8. Group members arrive in the order
// already chosen by the caller. The race supports up to twelve members.
template <typename Random>
void AssignShuffledCpuTargetRanks(std::span<unsigned> ranks, unsigned firstRank,
        bool useMidpoint, Random &raceRandom) {
    if (ranks.empty()) return;

    std::uint32_t remainingPermutations = 1;
    for (unsigned count = 2; count <= ranks.size(); ++count) {
        remainingPermutations *= count;
    }

    // 80739944 uses half the range in its deterministic mode. Otherwise
    // 805555CC consumes one bounded value from the race manager's RNG.
    std::uint32_t permutation = useMidpoint ? remainingPermutations / 2 :
            raceRandom.getU32(remainingPermutations);
    unsigned used = 0;
    for (unsigned member = 0; member < ranks.size(); ++member) {
        remainingPermutations /= ranks.size() - member;
        auto unusedIndex = permutation / remainingPermutations;
        permutation %= remainingPermutations;
        for (unsigned index = 0; index < ranks.size(); ++index) {
            const unsigned bit = 1u << index;
            if ((used & bit) != 0) continue;
            if (unusedIndex == 0) {
                ranks[member] = firstRank + index;
                used |= bit;
                break;
            }
            --unusedIndex;
        }
    }
}

// 8073F8F8 uses the same group base with no permutation or RNG draw.
inline void AssignSequentialCpuTargetRanks(std::span<unsigned> ranks, unsigned firstRank) {
    for (unsigned member = 0; member < ranks.size(); ++member) {
        ranks[member] = firstRank + member;
    }
}

// 80741A10 fills each group and immediately assigns its ranks before
// selecting members of the next group. Results follow the actor list order.
template <typename Random>
[[nodiscard]] std::array<int, 12> AssignOrdinaryCpuTargetRanks(
        std::span<const CpuTargetRankCandidate> candidates, unsigned playerCount,
        unsigned nonCpuCount, bool selectByRaceValue, bool useMidpoint, Random &raceRandom) {
    std::array<int, 12> ranks;
    ranks.fill(-1);
    if (candidates.size() > ranks.size()) return ranks;

    std::array<CpuTargetRankCandidate, 12> working;
    std::copy(candidates.begin(), candidates.end(), working.begin());
    const auto actors = std::span(working).first(candidates.size());
    const auto layout = CpuTargetRankGroupLayout(playerCount, nonCpuCount);
    using Selection = CpuRankMemberSelection;
    const auto first = selectByRaceValue ? Selection::LowestRaceValue :
            Selection::HighestScenarioScore;
    const auto later = selectByRaceValue ? Selection::LowestRaceValue :
            Selection::RandomUnassigned;
    const Selection selections[]{first, later, later};

    for (unsigned group = 0; group < layout.size(); ++group) {
        std::array<unsigned, 12> members;
        unsigned count = 0;
        for (unsigned attempt = 0; attempt < layout[group].count; ++attempt) {
            const auto *selected = SelectCpuRankMember(actors, selections[group], -1,
                    useMidpoint, raceRandom);
            if (!selected) continue;
            const auto index = static_cast<unsigned>(selected - actors.data());
            actors[index].assigned = true;
            members[count++] = index;
        }

        std::array<unsigned, 12> assignedRanks;
        const auto out = std::span(assignedRanks).first(count);
        if (group == 0) {
            AssignShuffledCpuTargetRanks(out, layout[group].firstRank, useMidpoint, raceRandom);
        } else {
            AssignSequentialCpuTargetRanks(out, layout[group].firstRank);
        }
        for (unsigned i = 0; i < count; ++i) ranks[members[i]] = assignedRanks[i];
    }
    return ranks;
}

} // namespace Kinoko::System
