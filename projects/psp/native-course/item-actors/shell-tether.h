#pragma once

#include "item-source-data.h"
#include "kart-item-owner.h"
#include "trail-course.h"

namespace KartItem {

// Both single shells use the same source PlayerObj trail code as the single
// Banana. Their object IDs make the original trail code flip the model axis.
struct ShellTether {
    Banana::TrailMotion motion{};
    unsigned objectId = 0;
    uint16_t directionFlags = 0;
    bool buttonHeld = false;

    void Attach(unsigned object, const Banana::TrailFrame& frame, float stickY)
    {
        objectId = object;
        const float radius = PspItemSource::ObjectShapes[objectId].courseRadius;
        motion = {};
        motion.trail = Banana::PrepareTrail(frame.kartCenter, frame.kartForward, frame.kartUp,
                                           frame.rearExtent, frame.verticalExtent, frame.kartScale,
                                           frame.scaleY, radius, objectId);
        buttonHeld = true;
        directionFlags = Banana::UpdateDirectionFlags(0, stickY);
    }

    Banana::TrailRelease Tick(Banana::TrailFrame frame, float stickY, bool itemHeld,
                              bool releaseAllowed)
    {
        const auto edges = Banana::ReadItemButton(buttonHeld, itemHeld);
        buttonHeld = edges.held;
        directionFlags = Banana::UpdateDirectionFlags(directionFlags, stickY);
        frame.object = objectId;
        frame.attachedCount = 1;
        frame.radius = PspItemSource::ObjectShapes[objectId].courseRadius;
        frame.previousCollisionPosition = motion.trail.center;
        Banana::AdvanceTrail(motion, frame, Banana::QueryTrailCourse);
        return Banana::SelectTrailRelease(false, edges.released && releaseAllowed, true, false, false);
    }
};

}
