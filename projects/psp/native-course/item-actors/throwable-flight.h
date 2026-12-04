#pragma once

#include "banana-flight.h"
#include "item-blast.h"

#include <algorithm>
#include <cstdint>

namespace KartItem {

struct ThrowableFlight {
    Banana::FlightProperties movement;
    float wallResponse;
};

// ObjFIB::Update (807A79E0), reading the authored 808A56C0 block.
constexpr ThrowableFlight FakeBoxFlight(uint32_t flags)
{
    return flags & 0x02000000u ? ThrowableFlight{{2.1f, .996f}, .45f}
                              : ThrowableFlight{{1.8f, .97f}, 0.f};
}

// ObjBomb's course update (807A4B48) supplies the launch-dependent response
// coefficient only when the ordinary dropped branch is active.
constexpr ThrowableFlight BombFlight(uint32_t flags, float wallResponse)
{
    return flags & 0x02000000u ? ThrowableFlight{{2.3f, .999f}, .45f}
                              : ThrowableFlight{{2.8f, .973f}, wallResponse};
}

struct BombFuse {
    int ticks;
    int flashTicks;
    int deferredTicks;

    // ObjBomb::Update (807A4CDC) runs this stage before the proximity query.
    template <class CheckExplosion>
    void Advance(uint32_t flags, CheckExplosion checkExplosion)
    {
        if (!(flags & 0x40u) || ticks < 0) checkExplosion();
        --ticks;
        if (deferredTicks > 0) {
            --deferredTicks;
            if (!ticks) ticks = 16;
        }
    }

    // ObjBomb::Update 807A4DF4 through 807A4E28. A bomb above
    // its movement-mode threshold bypasses both proximity and fuse flash.
    static constexpr bool UsesFuseEffects(uint32_t flags, float releaseMode)
    {
        return releaseMode < (flags & 0x02000000u ? 2.f : 3.f);
    }

    bool TracksProximity(uint32_t flags) const
    {
        return !(flags & 0x8000u) && !deferredTicks;
    }

    // The closest eligible racer's squared distance is recorded by
    // 807A5D88 before the thresholds at 807A4E98 are applied.
    void ApplyProximity(float squaredDistance, float triggerRadiusSquared, int triggerFuse)
    {
        if (deferredTicks || squaredDistance > triggerRadiusSquared * 64.f) return;
        if (squaredDistance > triggerRadiusSquared * 16.f) {
            ticks = std::min(ticks, triggerFuse);
        } else if (squaredDistance > triggerRadiusSquared * 4.f) {
            ticks = std::min(ticks, triggerFuse >> 1);
        } else if (squaredDistance > triggerRadiusSquared) {
            ticks = std::min(ticks, triggerFuse >> 2);
        } else if (ticks > 4) {
            ticks = 4;
            flashTicks = 3;
        }
    }

    void AdvanceFlash()
    {
        if (ticks < 210 && --flashTicks <= 0)
            flashTicks = std::max(8, ticks >> 2);
    }
};

}
