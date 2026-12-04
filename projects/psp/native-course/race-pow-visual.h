#pragma once

#include "item-actors/item-model.h"
#include "pow-sequence.h"

namespace ItemModelVisual {

// PowScreen::UpdateModel (807B29DC) uses the inverse view basis,
// translates from the target kart, then applies StaticR 808A5FB8.
inline KartItem::Model PowScreenPose(ScePspFVector3 kart, ScePspFVector3 right,
                                     ScePspFVector3 up, ScePspFVector3 forward,
                                     PowSequence::ModelPose animation)
{
    constexpr float Height = 2.5f;
    constexpr float Forward = .3f;
    constexpr float Scale = 1.3f;
    const ScePspFVector3 position{
        kart.x + Height * up.x + Forward * forward.x,
        kart.y + Height * up.y + Forward * forward.y,
        kart.z + Height * up.z + Forward * forward.z,
    };
    return {11, position, right, up, {-forward.x, -forward.y, -forward.z}, Scale, animation.frame};
}

}
