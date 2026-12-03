#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ItemSound {

struct DistanceFalloff {
    float maxVolumeDistance, unitDistance;
    uint8_t curve, ratio;
};

// Sound3DEngine's volume helper (8009C660) evaluates the archive's decay
// factor in 1/256 increments, using the listener's configured distances.
inline float DistanceGain(float distance, DistanceFalloff falloff)
{
    if (!(distance > falloff.maxVolumeDistance) || !(falloff.unitDistance > 0.f))
        return 1.f;
    const float units = (distance - falloff.maxVolumeDistance) / falloff.unitDistance;
    const float factor = float(falloff.ratio) * .00390625f;
    switch (falloff.curve) {
    case 1: return std::pow(factor, units);
    case 2: return std::max(0.f, 1.f - (1.f - factor) * units);
    default: return 1.f;
    }
}

// The Wii's two-channel branch (8009CDD0) uses the listener's horizontal
// angle, narrowing close sources and panning rear sources back toward center.
inline float ListenerPan(float right, float forward, float distance, float interior)
{
    constexpr float Pi = 3.1415927410125732f;
    constexpr float Width = .7853981852531433f;
    if (distance <= 0.f || interior <= 0.f) return 0.f;
    const float horizontal = std::hypot(right, forward);
    if (horizontal <= 0.f) return 0.f;
    const float angle = std::atan2(right, forward);
    const float magnitude = std::abs(angle);
    const float pan = magnitude < Width ? magnitude / Width :
        magnitude < Pi - Width ? 1.f : (Pi - magnitude) / Width;
    return std::copysign(pan, angle) * .8999999761581421f *
        ((horizontal * horizontal) / (distance * interior));
}

}
