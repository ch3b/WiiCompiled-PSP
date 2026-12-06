#pragma once

#include "boost-smoke-emission.h"
#include "boost-smoke-point.h"
#include "boost-socket-resource.h"
#include "boost-turbo-field.h"
#include "item-pickup-fields.h"

namespace BoostEffects {

class SmokeMotion {
public:
    enum class Kind : unsigned { Gas, Burst, Turbo };

    struct Particle {
        ItemPickup::Vec3 position, velocity, fieldDirection;
        float birthScale;
        unsigned age, life;
        Kind kind;
    };

    bool Bind(std::span<const uint8_t> records, const ItemPickup::EmitterBank& sineSource)
    {
        bank_ = nullptr;
        if (records.size() < 48 || std::memcmp(records.data(), "WCBOOST1", 8) != 0) return false;
        for (unsigned i = 0; i < emitters_.size(); ++i) {
            const unsigned offset = Word(records, 8 + 8 * i), size = Word(records, 12 + 8 * i);
            if (offset > records.size() || size > records.size() - offset ||
                !emitters_[i].Bind(records.subspan(offset, size)) ||
                !emission_[i].Bind(emitters_[i])) return false;
        }
        for (unsigned i = 0; i < point_.size(); ++i)
            if (!point_[i].Bind(emitters_[i], sineSource.SineTable()) ||
                !fields_[i].Bind(emitters_[i])) return false;

        if (!sphere_.Bind(sineSource, emitters_[2]) || !turbo_.Bind(emitters_[2], sineSource.SineTable()))
            return false;
        fieldDirection_ = ItemPickup::DirectionFromAngles(sineSource.SineTable(), turbo_.Angles());
        bank_ = &sineSource;
        return true;
    }

    SmokeEmission NewEmitter(Kind kind) const
    {
        if (!bank_) return {};
        auto controller = emission_[unsigned(kind)];
        controller.Start();
        return controller;
    }

    template<class Emit>
    void EmitAtSocket(Kind kind, SmokeEmission::Sample rate, uint32_t& seed, const Affine& socket, Emit emit) const
    {
        using namespace ItemPickup;
        if (!bank_) return;
        const unsigned index = unsigned(kind);
        const auto direction = [&](Vec3 vector) {
            const auto row = [&](unsigned i) {
                return socket[i][0] * vector.x + socket[i][1] * vector.y + socket[i][2] * vector.z;
            };
            return Vec3{row(0), row(1), row(2)};
        };
        const Vec3 gravity = kind == Kind::Turbo ? direction(fieldDirection_) : Vec3{};
        for (unsigned i = 0; i < rate.births; ++i) {
            ParticleBirth birth;
            const bool born = kind == Kind::Turbo ? sphere_.NextParticle(emitters_[index], seed, birth)
                : point_[index].Generate(seed, rate.directionalSpeed, birth);
            if (!born) continue;

            auto origin = direction(birth.position);
            origin.x += socket[0][3];
            origin.y += socket[1][3];
            origin.z += socket[2][3];
            emit(Particle{origin, direction(birth.velocity), gravity, birth.scale, 0, birth.life, kind});
        }
    }

    bool Tick(Particle& particle) const
    {
        if (!bank_ || !particle.life) return false;
        if (++particle.age >= particle.life) {
            particle.life = 0;
            return false;
        }
        const bool turbo = particle.kind == Kind::Turbo;
        const float strength = turbo ? turbo_.Strength(particle.age) : 0.f;
        const auto change = turbo ?
            ItemPickup::Vec3{particle.fieldDirection.x * strength, particle.fieldDirection.y * strength,
                             particle.fieldDirection.z * strength} :
            fields_[unsigned(particle.kind)].VelocityChange(particle.velocity, *bank_);
        particle.velocity.x += change.x;
        particle.velocity.y += change.y;
        particle.velocity.z += change.z;
        particle.position.x += particle.velocity.x;
        particle.position.y += particle.velocity.y;
        particle.position.z += particle.velocity.z;
        return true;
    }

private:
    static unsigned Word(std::span<const uint8_t> data, unsigned at)
    {
        return unsigned(data[at]) | unsigned(data[at + 1]) << 8 |
               unsigned(data[at + 2]) << 16 | unsigned(data[at + 3]) << 24;
    }

    const ItemPickup::EmitterBank* bank_{};
    std::array<ItemPickup::EmitterRecord, 3> emitters_;
    std::array<SmokeEmission, 3> emission_;
    std::array<SmokePointSpawn, 2> point_;
    std::array<ItemPickup::ParticleFields, 2> fields_;
    ItemPickup::SphereSpawn sphere_;
    TurboField turbo_;
    ItemPickup::Vec3 fieldDirection_{};
};

}
