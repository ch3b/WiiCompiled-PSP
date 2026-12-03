#pragma once

#include <span>

namespace Kinoko::System {

struct CpuGrandPrixSpeedController {
    float immediateOffset;
    float comparisonOffset;
    float ramp;
    float belowTargetOffset;
    float decayWeight;
    float decayValue;
    float lastBase;
};

// 8073958C and 80743CD4. The two indices come from the CPU manager's
// tuning group and its subprofile. Callers provide source indices 0..2.
[[nodiscard]] constexpr CpuGrandPrixSpeedController InitialCpuGrandPrixSpeedController(
        unsigned tuningGroup, unsigned tuningSubprofile) {
    constexpr float Weights[3][3] = {
        {2.5f, 4.0f, 5.5f},
        {3.5f, 5.0f, 6.5f},
        {4.5f, 6.0f, 7.5f},
    };
    return {0.0f, 0.0f, 0.0f, 10.0f, Weights[tuningGroup][tuningSubprofile], 0.8f, 70.0f};
}

// 8073999C takes both speed-tuning indices from the engine class in GP.
[[nodiscard]] constexpr CpuGrandPrixSpeedController InitialOrdinaryGpSpeedController(
        unsigned engineClass) {
    return InitialCpuGrandPrixSpeedController(engineClass, engineClass);
}

// 80743DF4 ramps the speed controller's +24 coefficient before 80743FB8.
[[nodiscard]] inline float AdvanceCpuGrandPrixSpeedRamp(float coefficient) {
    constexpr float Step = 0.0003f;
    constexpr float Limit = 1.0f;
    const float next = coefficient + Step;
    return next > Limit ? Limit : next;
}

// 80743F1C. StaticR.rel at 808CB518 includes a neighbor on either side
// of the twelve one-based target ranks assigned by the CPU group.
[[nodiscard]] inline float CpuGrandPrixRankTarget(unsigned place, float rankBlend,
        float speedPresetScale) {
    constexpr float RankTargets[] = {
        -1.0f, -0.5f, 1.0f, 2.0f, 3.1f, 4.3f, 5.5f,
        6.8f, 8.1f, 9.4f, 10.8f, 12.2f, 13.6f, 15.0f,
    };
    constexpr float PresetFactor = 0.8f;
    const float current = RankTargets[place];
    const bool towardPrevious = rankBlend < 0.0f;
    const float neighbor = RankTargets[towardPrevious ? place - 1 : place + 1];
    const float difference = neighbor - current;
    const float weight = towardPrevious ? -rankBlend : rankBlend;
    const float weightedDifference = weight * difference;
    const float interpolated = current + weightedDifference;
    const float scale = PresetFactor * speedPresetScale;
    return scale * interpolated;
}

// 80744020–80744044. The decaying speed contribution is held until
// the race player's highest lap byte (+38) advances beyond 1.
[[nodiscard]] inline float AdvanceCpuGrandPrixSpeedDecay(float value, unsigned highestLap) {
    constexpr float Step = 0.0005f;
    if (highestLap <= 1) return value;
    const float next = value - Step;
    return next < 0.0f ? 0.0f : next;
}

struct CpuGrandPrixProgress {
    float distance;
    float gapToLeader;
};

// 8073F43C converts fractional race progress to course distance.
// 80741720 and 80741738 compare against the first CPU in race order.
[[nodiscard]] inline float CpuGrandPrixDistance(float raceCompletion, float courseLength) {
    return raceCompletion * courseLength;
}

inline void UpdateCpuGrandPrixLeaderGaps(std::span<CpuGrandPrixProgress> inRaceOrder) {
    if (inRaceOrder.empty()) return;

    const float leaderDistance = inRaceOrder.front().distance;
    inRaceOrder.front().gapToLeader = 0.0f;
    for (auto &racer : inRaceOrder.subspan(1)) {
        const float gap = leaderDistance - racer.distance;
        racer.gapToLeader = gap < 0.0f ? 0.0f : gap;
    }
}

struct CpuGrandPrixSpeedSelection {
    float base;
    float presetOffset;
    float decayingWeight;
    float decayingValue;
    float immediateOffset;
    float comparisonOffset;
    float higherTarget;
    float lowerOffset;
    float gain;
    float distanceScale;
    float distanceLimit;
    float routeDistance;
    float comparisonDistance;
    bool bypassDistance;
    bool limitForStatus;
};

// 80744044 through 80744154. Keep the source's intermediate rounded
// difference in the lower-distance branch before multiplying its weight.
[[nodiscard]] inline float SelectCpuGrandPrixSpeed(const CpuGrandPrixSpeedSelection &in) {
    const float weighted = in.decayingWeight * in.decayingValue;
    const float base = (in.presetOffset + in.base) + weighted;
    float selected = base + in.immediateOffset;
    if (!in.bypassDistance) {
        const float current = in.comparisonOffset + selected;
        const float delta = in.comparisonDistance - in.routeDistance;
        float ratio = (delta > 0.0f ? delta : -delta) / in.distanceScale;
        if (ratio > in.distanceLimit) ratio = in.distanceLimit;
        else if (ratio < 0.0f) ratio = 0.0f;
        if (delta > 0.0f) {
            selected = current + (ratio * in.gain) * (in.higherTarget - current);
        } else {
            selected = current + ratio * ((current + in.lowerOffset) - current);
        }
    }
    return in.limitForStatus ? selected * 0.8f : selected;
}

struct CpuGrandPrixSpeedFrame {
    float presetBase;
    float presetRankScale;
    float presetCap;
    unsigned targetRank;
    float rankBlend;
    float gapToCpuLeader;
    unsigned cpuPosition;
    unsigned highestLap;
    bool driftAuto;
};

// 80743DF4 and 80743FB8. Offsets supplied by the other strategies retain
// their source lifetime: only the immediate offset clears after use.
[[nodiscard]] inline float UpdateCpuGrandPrixSpeed(CpuGrandPrixSpeedController &state,
        const CpuGrandPrixSpeedFrame &frame) {
    constexpr float PresetBias = 70.0f;
    constexpr float GapScale = 4800.0f;
    state.ramp = AdvanceCpuGrandPrixSpeedRamp(state.ramp);
    state.decayValue = AdvanceCpuGrandPrixSpeedDecay(state.decayValue, frame.highestLap);
    state.lastBase = (PresetBias + frame.presetBase) + state.decayWeight * state.decayValue;
    const float rankTarget = CpuGrandPrixRankTarget(frame.targetRank, frame.rankBlend,
            frame.presetRankScale);
    const float cap = SelectCpuGrandPrixSpeed({frame.presetBase, PresetBias, state.decayWeight,
            state.decayValue, state.immediateOffset, state.comparisonOffset, frame.presetCap,
            state.belowTargetOffset, state.ramp, GapScale, 1.0f, frame.gapToCpuLeader, rankTarget,
            frame.cpuPosition == 1, frame.driftAuto});
    state.immediateOffset = 0.0f;
    return cap;
}

// 8057BCFC–8057BD34. The CPU override is applied to the base of the
// normal acceleration limit. Existing jump and airborne limits take priority.
[[nodiscard]] constexpr float CpuKartAccelerationSpeedLimit(float base, float jumpPadLimit,
        float cpuLimit, bool jumpPad, bool cpu, bool touchingGround) {
    if (jumpPad) return jumpPadLimit;
    return cpu && touchingGround ? cpuLimit : base;
}

} // namespace Kinoko::System
