#pragma once

#include "item-lightning-emitter.h"

namespace ItemPickup {

class LightningElectricPlayback {
public:
    struct Attachment {
        Vec3 position, firstAxis, secondAxis, thirdAxis, scale;
        bool active = false;
    };

    bool Bind(const LightningBank& bank, std::span<const uint8_t> sine)
    {
        if (sine.size() != EmitterBank::SineTableBytes ||
            !emitter_.Bind(bank.Emitter("rk_thunderBiri")) ||
            !style_.Bind(bank, "rk_thunderBiri"))
            return false;
        sine_ = sine;
        return true;
    }

    bool BindCloudWarning(const LightningBank& bank, std::span<const uint8_t> sine)
    {
        if (!emitter_.Bind(bank.Emitter("rk_kaminariGumoPre")) ||
            !style_.BindCloudWarning(bank, sine)) return false;
        sine_ = sine;
        return true;
    }

    void TickCloudWarning(Vec3 position, bool active, uint32_t& seed)
    {
        const Attachment attachment{position, {1,0,0}, {0,1,0}, {0,0,1}, {1,1,1}, active};
        Tick(std::span(&attachment, 1), seed);
    }

    void Tick(std::span<const Attachment> attachments, uint32_t& systemSeed)
    {
        if (sine_.empty()) return;
        for (unsigned racer = 0; racer < attachments.size() && racer < racers_.size(); ++racer) {
            const auto& attachment = attachments[racer];
            const unsigned bit = 1u << racer;
            if (!attachment.active && !(occupied_ & bit)) continue;
            auto& state = racers_[racer];
            for (auto& particle : state.particles)
                if (particle.life && ++particle.age >= particle.life) particle.life = 0;
            if (!attachment.active) {
                state.active = false;
                if (std::none_of(state.particles.begin(), state.particles.end(),
                                 [](const Particle& particle) { return particle.life; }))
                    occupied_ &= ~bit;
                continue;
            }
            occupied_ |= bit;
            state.attachment = attachment;
            if (!state.active) {
                state.active = true;
                state.age = 0;
                state.seed = NextEffectSeed(systemSeed);
            }
            if (emitter_.Sample(state.age++).emissionCount < 1.f) continue;
            const auto birth = style_.Emit(sine_, state.seed);
            auto slot = std::find_if(state.particles.begin(), state.particles.end(),
                                     [](const Particle& particle) { return !particle.life; });
            if (slot != state.particles.end()) *slot = {birth.position, birth.velocity, birth.life, 0, birth.particleRandom};
        }
    }

    const LightningElectricParticle& Style() const { return style_; }

    template<class Draw>
    void ForEachParticle(Draw draw) const
    {
        if (!occupied_) return;
        for (const auto& state : racers_) {
            for (const auto& particle : state.particles) {
                if (!particle.life) continue;
                const auto& a = state.attachment;
                const float x = (particle.position.x + particle.velocity.x * particle.age) * a.scale.x;
                const float y = (particle.position.y + particle.velocity.y * particle.age) * a.scale.y;
                const float z = (particle.position.z + particle.velocity.z * particle.age) * a.scale.z;
                const Vec3 point{
                    a.position.x + x*a.firstAxis.x + y*a.secondAxis.x + z*a.thirdAxis.x,
                    a.position.y + x*a.firstAxis.y + y*a.secondAxis.y + z*a.thirdAxis.y,
                    a.position.z + x*a.firstAxis.z + y*a.secondAxis.z + z*a.thirdAxis.z,
                };
                const auto pose = style_.Sample(particle.age, particle.random);
                draw(point, pose, particle.age, a.scale);
            }
        }
    }

private:
    struct Particle { Vec3 position, velocity; unsigned life, age, random; };
    struct Racer {
        Attachment attachment{};
        std::array<Particle, 3> particles{};
        uint32_t seed = 0;
        unsigned age = 0;
        bool active = false;
    };
    std::array<Racer, 12> racers_{};
    unsigned occupied_ = 0;
    LightningEmitter emitter_;
    LightningElectricParticle style_;
    std::span<const uint8_t> sine_;
};

}
