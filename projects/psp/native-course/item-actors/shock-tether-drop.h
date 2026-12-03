#pragma once

#include "banana-launch.h"
#include "trail-motion.h"

namespace KartItem {

// Item::PlayerObj::LoseItem selects 10 for damage reason 12.
// UpdateTetheredItems decrements before testing 8, 4, and 0.
class ShockTetherDrop {
public:
    void Start() { ticks_ = 10; }

    bool Active() const { return ticks_ != 0; }

    bool Tick(unsigned heldCount)
    {
        if (!heldCount) ticks_ = 0;
        if (!ticks_) return false;
        --ticks_;
        return ticks_ == 8 || ticks_ == 4 || ticks_ == 0;
    }

private:
    unsigned ticks_ = 0;
};

// Obj::807A6F74, with constants from StaticR at 808A5678.
// retainedVelocity is the actor's velocity before it leaves the tether.
inline Banana::Vector ShockDropVelocity(Banana::Vector retainedVelocity, Banana::Vector itemPosition,
                                       Banana::Vector kartPosition, Banana::Vector kartMotion,
                                       Banana::Vector up, unsigned remainingWithDrop,
                                       float objectLift)
{
    const auto project = [](Banana::Vector a, Banana::Vector b) {
        return std::fma(a.x, b.x, a.y * b.y) + a.z * b.z;
    };
    const auto planar = retainedVelocity + up * -project(retainedVelocity, up);
    const float lift = std::clamp(project(kartMotion, up), 0.f, 1.2f) +
                       objectLift;
    const auto outward = Banana::NormalizeTrail(itemPosition + kartPosition * -1.f, {});
    return planar + up * lift + outward * (13.f * float(remainingWithDrop));
}

}
