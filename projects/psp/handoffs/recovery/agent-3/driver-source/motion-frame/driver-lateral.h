#pragma once

#include <algorithm>
#include <cmath>

namespace RaceFx {

struct DriverLateralState {
    float limit = 0.0f;
    float lateral = 0.0f;
    float priorRotation = 0.0f;

    // PAL 807CD378–807CD558. The returned stick may be the AI or ordinary player input.
    // The caller zeros it for the original masked mode-27 branch.
    void Step(float rotation, float aiStick, bool rotating, bool reduced)
    {
        if (rotating) {
            limit = 1.0f;
            const float delta = rotation - priorRotation;
            const float predicted = rotation + 75.0f * delta;
            float adjustment = std::min(0.04f * std::fabs(predicted), 0.2f);
            if (predicted <= 0.0f) adjustment = -adjustment;
            priorRotation = rotation;
            lateral += adjustment;
        } else {
            priorRotation = 0.0f;
            lateral *= 0.9f;
        }
        const float previous = lateral;
        const float step = reduced ? 0.02f : 0.1f;
        if (aiStick > 0.2f) lateral += step;
        else if (aiStick < -0.2f) lateral -= step;

        const float target = std::fabs(aiStick) * (reduced ? 0.8f : 1.0f);
        const float difference = target - limit;
        const float scale = reduced ? 0.05f : 0.1f;
        limit += scale * difference;
        if (previous >= -limit && previous <= limit) {
            lateral = std::clamp(lateral, -limit, limit);
        } else if (lateral < -limit) {
            lateral += 0.1f;
        } else if (lateral > limit) {
            lateral -= 0.1f;
        }
    }
};

}
