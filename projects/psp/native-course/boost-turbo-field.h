#pragma once

#include "item-pickup-motion.h"

namespace BoostEffects {

class TurboField {
public:
    bool Bind(const ItemPickup::EmitterRecord& emitter, std::span<const uint8_t> sine)
    {
        *this = {};
        const auto source = emitter.ParticleCurve(4);
        // Original baked strength plus the gravity field parameter block.
        if (source.size() != 208 || source[0] != 0xab || source[1] != 0 ||
            source[2] != 7 || source[3] != 1 || source[4] != 0x10 ||
            source[8] || source[9] != SampleCount ||
            source[12] || source[13] || source[14] || source[15] != SampleCount * 4 ||
            source[28] || source[29] || source[30] || source[31] != 20 ||
            sine.size() != ItemPickup::EmitterBank::SineTableBytes)
            return false;
        const auto parameters = source.last(20);
        if (parameters[0] != 1 || parameters[1] != 1 || parameters[2] || parameters[3]) return false;
        angles_ = {ItemPickup::ReadFloat(parameters.data() + 8),
                   ItemPickup::ReadFloat(parameters.data() + 12),
                   ItemPickup::ReadFloat(parameters.data() + 16)};
        strength_ = source.subspan(32, SampleCount * 4);
        return true;
    }

    float Strength(unsigned age) const
    {
        if (strength_.empty()) return 0.f;
        const auto* value = strength_.data() + 4 * std::min(age, SampleCount - 1);
        return ItemPickup::ReadFloat(value);
    }

    ItemPickup::Vec3 Angles() const { return angles_; }

private:
    static constexpr unsigned SampleCount = 39;
    std::span<const uint8_t> strength_;
    ItemPickup::Vec3 angles_{};
};

}
