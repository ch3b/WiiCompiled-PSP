#pragma once

#include <algorithm>
#include <cmath>

namespace RaceFx {

// The source SetFrame calculation uses a separate single-precision multiply.
inline float DriverSteeringFrame(float lateral)
{
    return 15.0f + 15.0f * -lateral;
}

// PAL 807CD8A4–807CD97C. Range and maximum step are selected by the
// caller's controller/stunt branch. The reduced offset applies only to
// that controller type whose ordinary side offset is 10 degrees.
inline float StepDriverBodyYaw(float previous, float lateral, float range, float step,
                               bool left, bool right, bool largeOffset, bool reduceOffset)
{
    const float offset = largeOffset && !reduceOffset ? 10.0f : 5.0f;
    float target = -lateral * range;
    if (left) target += offset;
    else if (right) target -= offset;
    if (target > previous) return std::min(target, previous + step);
    return std::max(target, previous - step);
}

}
