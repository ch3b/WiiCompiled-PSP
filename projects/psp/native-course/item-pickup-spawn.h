#pragma once

#include "item-pickup-motion.h"

namespace ItemPickup {

class PickupSpawn {
public:
    bool Bind(const EmitterBank& bank)
    {
        root_ = {};
        if (!root_.Bind(bank.Record(EmitterKind::Root)) || root_.ParticleCurveCount() != 1 ||
            root_.Duration() != 1 || root_.StartDelay() != 0 || root_.BaseEmissionCount() != 1.f)
            return false;
        const auto childCurve = root_.ParticleCurve(0);
        if (childCurve.size() < 62 || childCurve[0] != 0xac || childCurve[2] != 5 ||
            childCurve[32] != 0 || childCurve[33] != 2 || childCurve[36] != 0 || childCurve[37] != 0 ||
            childCurve[60] != 0 || childCurve[61] != 0)
            return false;
        return BindChild(bank, EmitterKind::Chips, 8, chips_) &&
               BindChild(bank, EmitterKind::Shards, 12, shards_);
    }

    struct ChildSeeds { uint32_t chips, shards; };

    ChildSeeds SeedEmitters(uint32_t& systemSeed) const
    {
        // InitializeDatas (80028188): root and children take their authored
        // seed when present, otherwise take the high half of the system RNG.
        const auto seed = [&](const EmitterRecord& emitter) -> uint32_t {
            if (const auto authored = emitter.AuthoredSeed()) return authored;
            return NextEffectSeed(systemSeed);
        };
        seed(root_);
        return {seed(chips_.emitter), seed(shards_.emitter)};
    }

    template <class Spawn>
    void Emit(Vec3 origin, uint32_t chipSeed, uint32_t shardSeed, Spawn spawn) const
    {
        EmitChild(chips_, EmitterKind::Chips, origin, chipSeed, spawn);
        EmitChild(shards_, EmitterKind::Shards, origin, shardSeed, spawn);
    }

private:
    struct Child {
        EmitterRecord emitter;
        SphereSpawn sphere;
        unsigned count = 0;
    };

    static bool BindChild(const EmitterBank& bank, EmitterKind kind, unsigned count, Child& child)
    {
        child = {};
        if (!child.emitter.Bind(bank.Record(kind)) || child.emitter.StartDelay() != 0 ||
            child.emitter.Duration() != 1 || child.emitter.BaseEmissionCount() != float(count) ||
            !child.sphere.Bind(bank, child.emitter))
            return false;
        child.count = count;
        return true;
    }

    template <class Spawn>
    static void EmitChild(const Child& child, EmitterKind kind, Vec3 origin, uint32_t seed, Spawn& spawn)
    {
        for (unsigned index = 0; index < child.count; ++index) {
            ParticleBirth birth{};
            if (child.sphere.NextParticle(child.emitter, seed, birth)) spawn(kind, origin, birth);
        }
    }

    EmitterRecord root_;
    Child chips_, shards_;
};

}
