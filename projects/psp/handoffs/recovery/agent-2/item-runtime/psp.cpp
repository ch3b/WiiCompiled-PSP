#include "trail-course.h"
#include "trail-params.h"
#include "kart-item-owner.h"

Banana::TrailStart PrepareNativeTrail(Banana::Vector kartCenter, Banana::Vector kartForward,
                                     Banana::Vector kartUp, float rearExtent, float verticalExtent,
                                     float kartScale, float scaleY, float objectHeight, unsigned object)
{
    return Banana::PrepareTrail(kartCenter,kartForward,kartUp,rearExtent,verticalExtent,
                                kartScale,scaleY,objectHeight,object);
}

Banana::TrailRelease ChooseNativeTrailRelease(bool suppressLocalUse, bool acceptedRelease,
                                              bool activeHolder, bool waiting, bool eject)
{
    return Banana::SelectTrailRelease(suppressLocalUse,acceptedRelease,activeHolder,waiting,eject);
}

void FinishNativeTrailRelease(Banana::TrailActorRelease& state, bool applyRearModifier,
                             Banana::Vector authoredRelease, void (*detach)(), void (*onRelease)(),
                             bool (*launch)(uint32_t&), void (*onTetherEnd)())
{
    Banana::FinishTrailRelease(state, applyRearModifier, authoredRelease,
                               detach, onRelease, launch, onTetherEnd);
}


void AdvanceNativeTrail(Banana::TrailMotion& motion, const Banana::TrailFrame& frame)
{
    Banana::AdvanceTrail(motion, frame, Banana::QueryTrailCourse);
}


Banana::TrailDimensions ReadNativeTrailDimensions(const Kinoko::Kart::KartParam::Stats& stats)
{
    return Banana::ReadTrailDimensions(stats);
}


void UpdateNativeItemOwner(Banana::ItemOwner& state, const Banana::ItemOwnerFrame& frame,
                           Banana::WheelPivot wheel, float anchorForward)
{
    Banana::UpdateItemOwner(state,frame,wheel,anchorForward);
}
