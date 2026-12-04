#pragma once

#include <game/kart/KartParam.hh>

namespace Banana {
struct TrailDimensions {
    float rearExtent, verticalExtent;
};

inline TrailDimensions ReadTrailDimensions(Kinoko::Kart::KartParam::Stats::Body body, float rear, float vertical)
{
    using Body = Kinoko::Kart::KartParam::Stats::Body;
    // Kart::Link::GetRotatingItemsParams reads Stats at 0x170 through 0x17C.
    const float scale = body == Body::Handle_Relative_Bike ? .8f : .9f;
    return {rear * scale, vertical};
}

inline TrailDimensions ReadTrailDimensions(const Kinoko::Kart::KartParam::Stats& stats)
{
    return ReadTrailDimensions(stats.body, stats.itemUnk170, stats.itemUnk178);
}
}
