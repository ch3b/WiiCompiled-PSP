#pragma once

#include <algorithm>
#include <cmath>

namespace RaceFx {

struct DriverTransitionWeights {
    float previous;
    float active;
    bool detachPrevious;
};

// PAL AnmChrBlendHolder::ShouldDetachFromParent, 8055A618–8055A6B0.
// AttachNew initializes the previous clip to full weight.
inline DriverTransitionWeights AdvanceDriverTransition(float active, float rate)
{
    const float next = std::clamp(active + rate, 0.0f, 1.0f);
    return {1.0f - next, next, next == 1.0f};
}

// PAL nw4r::g3d::PlayPolicy_Loop (80060500) works over the span.
inline float LoopDriverFrame(float startFrame, float finalFrame, float frame)
{
    const float span = finalFrame - startFrame;
    if (frame >= 0.0f) return std::fmod(frame, span);
    const float remainder = std::fmod(frame + span, span);
    return remainder + (remainder < 0.0f ? span : 0.0f);
}

}
