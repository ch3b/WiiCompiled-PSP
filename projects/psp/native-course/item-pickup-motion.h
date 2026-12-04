#pragma once

#include "item-pickup-resource.h"

#include <cmath>
#include <limits>

namespace ItemPickup {

struct Vec3 {
    float x, y, z;
};

struct ParticleBirth {
    Vec3 position, velocity;
    float scale;
    unsigned life;
};

struct SinCosPair {
    float sine, cosine;
};

inline float ReadFloat(const uint8_t* bytes)
{
    const uint32_t bits = uint32_t(bytes[0]) << 24 | uint32_t(bytes[1]) << 16 |
                          uint32_t(bytes[2]) << 8 | bytes[3];
    return std::bit_cast<float>(bits);
}

inline SinCosPair SinCos(std::span<const uint8_t> table, float radians)
{
    const float phase = radians * 40.7436637878418f;
    float wrapped = std::fabs(phase);
    if (wrapped >= 65536.f) wrapped = std::fmod(wrapped, 65536.f);
    const unsigned index = unsigned(wrapped);
    const float fraction = wrapped - float(index);
    const auto* row = table.data() + (index & 255) * 16;
    const float sine = std::fma(ReadFloat(row + 8), fraction, ReadFloat(row));
    const float cosine = std::fma(ReadFloat(row + 12), fraction, ReadFloat(row + 4));
    return {phase < 0.f ? -sine : sine, cosine};
}

// 80037070 and the emitter angle path both transform the local +Y axis.
inline Vec3 DirectionFromAngles(std::span<const uint8_t> table, Vec3 angles)
{
    const auto [sinX, cosX] = SinCos(table, angles.x);
    const auto [sinY, cosY] = SinCos(table, angles.y);
    const auto [sinZ, cosZ] = SinCos(table, angles.z);
    return {std::fma(cosZ * sinX, sinY, -sinZ * cosX),
            std::fma(sinZ * sinX, sinY, cosZ * cosX), cosY * sinX};
}

class SphereSpawn {
public:
    bool Bind(const EmitterBank& bank, const EmitterRecord& emitter)
    {
        return Bind(bank.SineTable(), emitter);
    }

    bool Bind(std::span<const uint8_t> sineTable, const EmitterRecord& emitter)
    {
        *this = {};
        // Both pickup children select this uniform, non-distributed sphere
        // form. The two alternate sphere paths use different RNG ordering.
        if (sineTable.size() != EmitterBank::SineTableBytes || emitter.FormFlags() != 0x02040008) return false;

        radius_ = emitter.FormParameter(0);
        innerRadius_ = emitter.FormParameter(1) / 100.f;
        firstAzimuth_ = emitter.FormParameter(2);
        azimuthRange_ = emitter.FormParameter(3) - firstAzimuth_;
        if (!std::isfinite(radius_) || !std::isfinite(innerRadius_) ||
            !std::isfinite(firstAzimuth_) || !std::isfinite(azimuthRange_)) return false;
        constexpr float minimumRadius = std::numeric_limits<float>::epsilon();
        if (std::fabs(radius_) <= minimumRadius) radius_ = minimumRadius;
        sineTable_ = sineTable;
        return true;
    }

    Vec3 NextPosition(uint32_t& seed) const
    {
        if (sineTable_.empty()) return {};
        // EmitterFormSphere::Emission (80039234–80039390) consumes the
        // radial, azimuth and inclination draws in that order.
        const float radialFraction = NextRandom(seed);
        const float radialScale = radialFraction + innerRadius_ * (1.f - radialFraction);
        const float azimuth = firstAzimuth_ + azimuthRange_ * NextRandom(seed);
        const float inclination = 1.5707963705062866f + 3.1415927410125732f * NextRandom(seed);

        const auto [sinInclination, cosInclination] = SinCos(sineTable_, inclination);
        const auto [sinAzimuth, cosAzimuth] = SinCos(sineTable_, azimuth);
        const float radius = radius_ * radialScale;
        return {sinAzimuth * (-cosInclination * radius), -sinInclination * radius,
                cosAzimuth * (cosInclination * radius)};
    }

    bool NextParticle(const EmitterRecord& emitter, uint32_t& seed, ParticleBirth& particle) const
    {
        const auto params = emitter.EmitterParameters();
        if (sineTable_.empty() || params.empty() || emitter.FormFlags() != 0x02040008)
            return false;

        // The single-view pickup resources use the radial speed and an
        // optional fixed directional contribution. Split-screen shards have
        // a different, randomized direction path in CalcVelocity.
        if (ReadFloat(params.data() + 60) != 0.f || ReadFloat(params.data() + 64) != 0.f ||
            ReadFloat(params.data() + 68) != 0.f || ReadFloat(params.data() + 80) != 0.f)
            return false;

        particle.position = NextPosition(seed);
        // CalcVelocity (80037630) uses the sphere normal for the radial term.
        const auto& p = particle.position;
        const float lengthSquared = std::fma(p.z, p.z, p.x * p.x) + p.y * p.y;
        const float inverseLength = lengthSquared > 0.f ? 1.f / std::sqrt(lengthSquared) : 0.f;
        const float radialSpeed = ReadFloat(params.data() + 56);
        particle.velocity = {(p.x * inverseLength) * radialSpeed,
                             (p.y * inverseLength) * radialSpeed,
                             (p.z * inverseLength) * radialSpeed};
        const float directionalSpeed = ReadFloat(params.data() + 76);
        if (directionalSpeed != 0.f) {
            const auto direction = DirectionFromAngles(sineTable_,
                {ReadFloat(params.data() + 84), ReadFloat(params.data() + 88), ReadFloat(params.data() + 92)});
            particle.velocity.x += direction.x * directionalSpeed;
            particle.velocity.y += direction.y * directionalSpeed;
            particle.velocity.z += direction.z * directionalSpeed;
        }

        if (const auto variation = std::bit_cast<int8_t>(params[54])) {
            const float signedDraw = 2.f * NextRandom(seed) - 1.f;
            const float multiplier = 1.f - (0.01f * float(variation)) * signedDraw;
            particle.velocity.x *= multiplier;
            particle.velocity.y *= multiplier;
            particle.velocity.z *= multiplier;
        }

        // Sphere::Emission draws the scale variance before CalcLife.
        const float draw = NextRandom(seed);
        particle.life = emitter.ParticleLife(seed);
        particle.scale = 1.f + (0.01f * float(std::bit_cast<int8_t>(params[55]))) * draw;
        return true;
    }

private:
    std::span<const uint8_t> sineTable_;
    float radius_ = 0.f, innerRadius_ = 0.f, firstAzimuth_ = 0.f, azimuthRange_ = 0.f;
};

}
