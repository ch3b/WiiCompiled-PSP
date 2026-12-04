#pragma once

#include "item-pickup-fields.h"
#include "item-pickup-material.h"
#include "item-pickup-particle.h"
#include "item-pickup-spawn.h"

namespace ItemPickup {

// The caller binds the original single-view emitter bank for the race and
// advances the playback on race ticks. The output stays in Wii world units.
class PickupPlayback {
public:
    bool Bind(const EmitterBank& bank)
    {
        bank_ = nullptr;
        if (!spawn_.Bind(bank)) return false;
        for (unsigned i = 0; i < emitters_.size(); ++i) {
            EmitterRecord record;
            const auto kind = static_cast<EmitterKind>(i + 1);
            if (!record.Bind(bank.Record(kind)) || !emitters_[i].fields.Bind(record) ||
                !emitters_[i].style.Bind(record) || !emitters_[i].material.Read(record))
                return false;
        }
        particles_ = {};
        bank_ = &bank;
        return true;
    }

    void Emit(Vec3 origin, uint32_t& effectsSeed)
    {
        if (!bank_) return;
        const auto seeds = spawn_.SeedEmitters(effectsSeed);
        Emit(origin, seeds.chips, seeds.shards);
    }

    void Emit(Vec3 origin, uint32_t chipSeed, uint32_t shardSeed)
    {
        if (!bank_) return;
        spawn_.Emit(origin, chipSeed, shardSeed, [&](EmitterKind kind, Vec3 center, const ParticleBirth& birth) {
            const auto slot = std::find_if(particles_.begin(), particles_.end(),
                [](const Particle& particle) { return particle.life == 0; });
            if (slot == particles_.end()) return;
            *slot = {{center.x + birth.position.x, center.y + birth.position.y, center.z + birth.position.z},
                     birth.velocity, birth.scale, birth.life, 0, kind};
        });
    }

    const ParticleMaterial& Material(EmitterKind kind) const { return At(kind).material; }

    void Tick()
    {
        if (!bank_) return;
        for (auto& particle : particles_) {
            if (!particle.life) continue;
            if (++particle.age >= particle.life) {
                particle.life = 0;
                continue;
            }
            const auto& fields = At(particle.kind).fields;
            const auto change = fields.VelocityChange(particle.velocity, *bank_);
            particle.velocity.x += change.x;
            particle.velocity.y += change.y;
            particle.velocity.z += change.z;
            particle.position.x += particle.velocity.x;
            particle.position.y += particle.velocity.y;
            particle.position.z += particle.velocity.z;
        }
    }

    template <class Draw>
    void ForEachActive(Draw draw) const
    {
        for (const auto& particle : particles_) {
            if (!particle.life) continue;
            const auto visual = At(particle.kind).style.Sample(particle.age, particle.life, particle.birthScale);
            draw(particle.kind, particle.position, particle.velocity, visual);
        }
    }

private:
    struct Emitter {
        ParticleFields fields;
        ParticleStyle style;
        ParticleMaterial material;
    };
    struct Particle {
        Vec3 position{}, velocity{};
        float birthScale = 0.f;
        unsigned life = 0, age = 0;
        EmitterKind kind{};
    };

    const Emitter& At(EmitterKind kind) const { return emitters_[static_cast<unsigned>(kind) - 1]; }

    const EmitterBank* bank_ = nullptr;
    PickupSpawn spawn_;
    std::array<Emitter, 2> emitters_;
    // Native capacity for one simultaneous pickup per GP racer.
    std::array<Particle, 12 * (8 + 12)> particles_{};
};

}
