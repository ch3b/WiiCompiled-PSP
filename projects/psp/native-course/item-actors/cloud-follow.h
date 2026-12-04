#pragma once

#include "banana-launch.h"

#include <algorithm>

namespace KartItem {

class CloudFollow {
public:
    void Spawn(Banana::Vector point)
    {
        // ObjKumo::Start sets +68/+72/+76 and seeds +480/+484/+488
        // from that position. StaticR 808A5E88 supplies the initial height.
        point.y += 600.f;
        tracked_ = point;
        verticalRamp_ = horizontalRamp_ = bob_ = bobVelocity_ = 0.f;
    }

    void Transfer()
    {
        // 807B09F0 and 807B0B4C preserve the damped position and
        // reset the two follow ramps while kicking the vertical spring.
        verticalRamp_ = horizontalRamp_ = 0.f;
        bobVelocity_ = 10.f;
    }

    struct Target {
        Banana::Vector kartPosition;
        Banana::Vector trackDisplacement;
        float hopHeight;
        bool offlineSplit;
        bool forcedFollow;
    };

    Banana::Vector Step(const Target& target, unsigned age)
    {
        // ObjKumo::Update (807AF7B4–807AF9D0), StaticR 808A5F18–38.
        verticalRamp_ += .005f;
        if (target.forcedFollow) horizontalRamp_ = .5f;
        else if (age <= 520) horizontalRamp_ = std::min(.4f, horizontalRamp_ + .005f);
        else horizontalRamp_ = std::max(0.f, horizontalRamp_ - .005f);

        bobVelocity_ = bobVelocity_ * .93f - .02f * bob_;
        bob_ += bobVelocity_;
        Banana::Vector destination{
            target.kartPosition.x + target.trackDisplacement.x,
            target.kartPosition.y + target.trackDisplacement.y,
            target.kartPosition.z + target.trackDisplacement.z,
        };
        destination.y += (target.offlineSplit ? 295.f : 365.f) - target.hopHeight;
        const float vertical = std::min({verticalRamp_, horizontalRamp_, .3f});
        const float horizontal = std::max(horizontalRamp_, std::min(verticalRamp_, .4f));
        tracked_.x += horizontal * (destination.x - tracked_.x);
        tracked_.y += vertical * (destination.y - tracked_.y);
        tracked_.z += horizontal * (destination.z - tracked_.z);
        return {tracked_.x, tracked_.y + bob_, tracked_.z};
    }

private:
    Banana::Vector tracked_{};
    float verticalRamp_ = 0, horizontalRamp_ = 0, bob_ = 0, bobVelocity_ = 0;
};

}
