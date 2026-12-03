#pragma once

#include "item-pickup-motion.h"

namespace ItemPickup {

class ParticleFields {
public:
    bool Bind(const EmitterRecord& emitter)
    {
        *this = {};
        for (unsigned index = 0; index < emitter.ParticleCurveCount(); ++index) {
            const auto curve = emitter.ParticleCurve(index);
            if (curve[0] != 0xac || curve[2] != 7) continue;
            if (Read32(curve.data() + 12) || Read32(curve.data() + 16) ||
                Read32(curve.data() + 20) || Read32(curve.data() + 24))
                return false;
            const auto size = Read32(curve.data() + 28);
            if (size > curve.size() - 32) return false;
            const auto data = curve.subspan(32, size);
            if (curve[1] == 1 && size == 8 && Read32(data.data()) == 0x02000000u) {
                drag_ = ReadFloat(data.data() + 4);
                hasDrag_ = true;
            } else if (curve[1] == 0 && size == 20 && Read32(data.data()) == 0) {
                gravityStrength_ = ReadFloat(data.data() + 4);
                gravityAngles_ = {ReadFloat(data.data() + 8), ReadFloat(data.data() + 12),
                                  ReadFloat(data.data() + 16)};
                hasGravity_ = true;
            } else {
                return false;
            }
        }
        return hasDrag_;
    }

    Vec3 VelocityChange(Vec3 velocity, const EmitterBank& bank) const
    {
        // Both field curves accumulate a delta from the same pre-field velocity.
        // 800340E0 subtracts one from the drag parameter before multiplication.
        Vec3 delta{};
        if (hasGravity_) {
            const auto direction = DirectionFromAngles(bank.SineTable(), gravityAngles_);
            delta = {direction.x * gravityStrength_, direction.y * gravityStrength_,
                     direction.z * gravityStrength_};
        }
        if (hasDrag_) {
            const float factor = drag_ - 1.f;
            delta.x += velocity.x * factor;
            delta.y += velocity.y * factor;
            delta.z += velocity.z * factor;
        }
        return delta;
    }

private:
    static uint32_t Read32(const uint8_t* bytes)
    {
        return uint32_t(bytes[0]) << 24 | uint32_t(bytes[1]) << 16 |
               uint32_t(bytes[2]) << 8 | bytes[3];
    }

    static float ReadFloat(const uint8_t* bytes) { return std::bit_cast<float>(Read32(bytes)); }

    Vec3 gravityAngles_{};
    float gravityStrength_ = 0.f;
    float drag_ = 1.f;
    bool hasGravity_ = false, hasDrag_ = false;
};

}
