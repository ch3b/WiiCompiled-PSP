#pragma once

#include "item-pickup-motion.h"

namespace BoostEffects {

class SmokePointSpawn {
public:
    bool Bind(ItemPickup::EmitterRecord record, std::span<const uint8_t> sine)
    {
        *this = {};
        const auto p = record.EmitterParameters();
        if (p.size() < 140 || record.FormFlags() != 9 ||
            sine.size() != ItemPickup::EmitterBank::SineTableBytes) return false;
        for (const unsigned at : {60u, 64u, 68u, 80u})
            if (ItemPickup::ReadFloat(p.data() + at) != 0.f) return false;
        const auto duration = record.Duration();
        if (duration != 25 && duration != 65535) return false;
        emitter_ = record;
        sine_ = sine;
        return true;
    }

    bool Generate(uint32_t& seed, float directionalSpeed, ItemPickup::ParticleBirth& birth) const
    {
        using namespace ItemPickup;
        if (sine_.empty()) return false;
        const auto p = emitter_.EmitterParameters();
        // 800381EC–80038310 draws a biased unit normal for Point form.
        float x = 2.f * NextRandom(seed) - 1.f;
        x *= .66f + (x < 0.f ? -.34f * x : .34f * x);
        constexpr float Pi = 3.1415927410125732f;
        const auto azimuth = SinCos(sine_, (Pi * NextRandom(seed)) * 2.f);
        const float radius = std::sqrt(std::max(0.f, 1.f - x * x));
        const float radial = ReadFloat(p.data() + 56);
        auto direction = DirectionFromAngles(sine_, {
            ReadFloat(p.data() + 84), ReadFloat(p.data() + 88), ReadFloat(p.data() + 92)});
        Vec3 velocity{x * radial + direction.x * directionalSpeed,
                      (azimuth.cosine * radius) * radial + direction.y * directionalSpeed,
                      (azimuth.sine * radius) * radial + direction.z * directionalSpeed};
        if (const auto variation = std::bit_cast<int8_t>(p[54])) {
            const float amount = 1.f - (.01f * float(variation)) * (2.f * NextRandom(seed) - 1.f);
            velocity = {amount * velocity.x, amount * velocity.y, amount * velocity.z};
        }
        const unsigned life = emitter_.ParticleLife(seed);
        // Point emission takes this scale draw even when the scale variation is zero.
        const float scale = 1.f + (.01f * float(std::bit_cast<int8_t>(p[55]))) * NextRandom(seed);
        birth = {{}, velocity, scale, life};
        return true;
    }

private:
    ItemPickup::EmitterRecord emitter_;
    std::span<const uint8_t> sine_;
};

}
