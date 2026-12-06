#pragma once

#include "boost-child-spawn.h"
#include "item-pickup-fields.h"
#include "item-pickup-particle.h"

namespace BoostEffects {

class ChildMotion {
public:
    struct Spark {
        ItemPickup::Vec3 position, velocity;
        float scale;
        unsigned age, life;
    };

    bool Bind(const ItemPickup::EmitterRecord& record, const ItemPickup::EmitterBank& shared)
    {
        bank_ = nullptr;
        if (!spawn_.Bind(record, shared.SineTable()) || !fields_.Bind(record) || !style_.Bind(record))
            return false;
        bank_ = &shared;
        return true;
    }

    template<class Emit>
    void Start(ItemPickup::Vec3 origin, uint32_t& seed, Emit emit) const
    {
        if (!bank_) return;
        spawn_.Emit(seed, [&](const ItemPickup::ParticleBirth& birth) {
            emit(Spark{origin, birth.velocity, birth.scale, 0, birth.life});
        });
    }

    bool Tick(Spark& spark) const
    {
        if (!bank_ || !spark.life) return false;
        if (++spark.age >= spark.life) {
            spark.life = 0;
            return false;
        }
        const auto delta = fields_.VelocityChange(spark.velocity, *bank_);
        spark.velocity.x += delta.x;
        spark.velocity.y += delta.y;
        spark.velocity.z += delta.z;
        spark.position.x += spark.velocity.x;
        spark.position.y += spark.velocity.y;
        spark.position.z += spark.velocity.z;
        return true;
    }

    ItemPickup::ParticleVisual Sample(const Spark& spark) const
    {
        return style_.Sample(spark.age, spark.life, spark.scale);
    }

private:
    const ItemPickup::EmitterBank* bank_{};
    ChildPointSpawn spawn_;
    ItemPickup::ParticleFields fields_;
    ItemPickup::ParticleStyle style_;
};

}
