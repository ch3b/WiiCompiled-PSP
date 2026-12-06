#pragma once

#include "item-pickup-motion.h"

namespace BoostEffects {

// Point-form portion of the original rk_miniTurbo1T0 child emission.
// A caller supplies the effect RNG and uses the parent transform when
// placing the child. It shares the source sine table with pickup effects.
class ChildPointSpawn {
public:
    bool Bind(const ItemPickup::EmitterRecord& emitter, std::span<const uint8_t> sineTable)
    {
        *this = {};
        const auto p = emitter.EmitterParameters();
        if (p.size() < 140 || sineTable.size() != ItemPickup::EmitterBank::SineTableBytes ||
            emitter.FormFlags() != 9 || emitter.BaseEmissionCount() != 2.f ||
            emitter.Duration() != 1 || emitter.StartDelay() != 0)
            return false;
        for (unsigned at : {56u, 60u, 64u, 68u})
            if (ItemPickup::ReadFloat(p.data() + at) != 0.f) return false;
        if (p[54] != 25 || p[55] != uint8_t(241)) return false;
        emitter_ = emitter;
        sineTable_ = sineTable;
        return true;
    }

    template<class Spawn>
    void Emit(uint32_t& seed, Spawn spawn) const
    {
        using namespace ItemPickup;
        if (sineTable_.empty()) return;
        const auto p = emitter_.EmitterParameters();
        const Vec3 tilt{ReadFloat(p.data() + 84), ReadFloat(p.data() + 88), ReadFloat(p.data() + 92)};
        const auto [sx, cx] = SinCos(sineTable_, tilt.x);
        const auto [sy, cy] = SinCos(sineTable_, tilt.y);
        const auto [sz, cz] = SinCos(sineTable_, tilt.z);
        const float speed = ReadFloat(p.data() + 76), spread = ReadFloat(p.data() + 80);
        constexpr float Pi = 3.1415927410125732f;
        for (unsigned i = 0; i < 2; ++i) {
            // 800381EC–80038310 constructs a normal from two draws even
            // when radial, axial and random velocity contributions are zero.
            NextEffectSeed(seed);
            NextEffectSeed(seed);
            // CalcVelocity takes the cone's azimuth then its pitch.
            const float azimuth = (Pi * NextRandom(seed)) * 2.f;
            const float elevation = spread * NextRandom(seed);
            const auto local = DirectionFromAngles(sineTable_, {elevation, azimuth, 0.f});
            const Vec3 rotation{
                cz * cy * local.x + (cz * sy * sx - sz * cx) * local.y + (cz * sy * cx + sz * sx) * local.z,
                sz * cy * local.x + (sz * sy * sx + cz * cx) * local.y + (sz * sy * cx - cz * sx) * local.z,
                -sy * local.x + cy * sx * local.y + cy * cx * local.z,
            };
            const float speedVariation = 1.f - (.01f * float(p[54])) * (2.f * NextRandom(seed) - 1.f);
            const float particleSpeed = speed * speedVariation;
            const unsigned life = emitter_.ParticleLife(seed);
            const float scale = 1.f + (.01f * float(std::bit_cast<int8_t>(p[55]))) * NextRandom(seed);
            spawn(ParticleBirth{{}, {rotation.x * particleSpeed, rotation.y * particleSpeed, rotation.z * particleSpeed}, scale, life});
        }
    }

private:
    ItemPickup::EmitterRecord emitter_;
    std::span<const uint8_t> sineTable_;
};

}
