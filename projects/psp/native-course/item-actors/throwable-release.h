#pragma once

#include "banana-launch.h"

#include <algorithm>
#include <cstdint>

namespace KartItem {

struct ThrowableRelease {
    Banana::ThrowableParameters parameters;
    bool forward;
    uint32_t flags;
};

struct BombRelease {
    ThrowableRelease throwable;
    float droppedWallResponse;
    unsigned fuse;
};

// ObjBomb::SetInitialPosition (807A4A18), constants from 808A5460 + 176..208.
// The rear throw writes the short fuse. A neutral press shares the forward
// throwable branch with the smaller initial speed.
[[nodiscard]] constexpr BombRelease SelectBombRelease(float ownerSpeed, uint16_t directionFlags)
{
    const float wallResponse = std::min(.3f + ownerSpeed * .007f, .8f);
    constexpr uint32_t launchFlags = 0x04040000u;
    if (directionFlags & 0x20u) {
        const float rearLift = std::clamp(15.f + ownerSpeed * 10.f, 15.f, 25.f);
        return {{{100.f, 50.f, rearLift, 2}, false, launchFlags}, wallResponse, 90};
    }
    return {{{directionFlags & 0x10u ? 100.f : 45.f, 50.f, 25.f, 3}, true, launchFlags},
            wallResponse, 0};
}

// ObjFIB::SetInitialPosition (807A7940), constants from 808A56C0 + 152..160.
[[nodiscard]] constexpr ThrowableRelease SelectFakeBoxRelease(uint16_t directionFlags)
{
    const bool forward = (directionFlags & 0x10u) != 0;
    return {{70.f, 45.f, 10.f, forward ? 3u : 1u}, forward, 0x00040000u};
}

template <class DirectionResolver, class SampleNoise>
bool ApplyThrowableRelease(Banana::Launch& launch, const Banana::LaunchOwner& owner,
                           ThrowableRelease release, DirectionResolver resolveDirection,
                           SampleNoise sampleNoise)
{
    launch.flags |= release.flags;
    return Banana::SetThrowableLaunch(launch, owner, release.forward, resolveDirection,
                                      sampleNoise, release.parameters);
}

}
