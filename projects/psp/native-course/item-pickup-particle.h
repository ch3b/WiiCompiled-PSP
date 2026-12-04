#pragma once

#include "item-pickup-curve.h"
#include "item-pickup-motion.h"

namespace ItemPickup {

struct ParticleVisual {
    std::array<uint8_t, 16> colors;
    std::array<float, 2> size;
    std::array<float, 2> scale;
};

class ParticleStyle {
public:
    bool Bind(const EmitterRecord& emitter)
    {
        *this = {};
        const auto parameters = emitter.ParticleParameters();
        if (parameters.size() < 32) return false;
        std::copy_n(parameters.begin(), base_.colors.size(), base_.colors.begin());
        for (unsigned axis = 0; axis < 2; ++axis) {
            base_.size[axis] = ReadFloat(parameters.data() + 16 + axis * 4);
            base_.scale[axis] = ReadFloat(parameters.data() + 24 + axis * 4);
        }
        for (unsigned index = 0; index < emitter.ParticleCurveCount(); ++index) {
            const auto source = emitter.ParticleCurve(index);
            if (source[0] != 0xab) continue;
            if (count_ == curves_.size() || !curves_[count_].Bind(source)) return false;
            ++count_;
        }
        return count_ != 0;
    }

    ParticleVisual Sample(unsigned age, unsigned life, float birthScale) const
    {
        auto sample = base_;
        for (unsigned index = 0; index < count_; ++index) {
            const auto& curve = curves_[index];
            const auto offset = curve.Offset();
            if (offset < sample.colors.size())
                curve.Sample(age, life, std::span(sample.colors).subspan(offset));
            else if (offset == 24)
                curve.Sample(age, life, std::span(sample.scale));
        }
        for (auto& scale : sample.scale) scale *= birthScale;
        return sample;
    }

private:
    static float ReadFloat(const uint8_t* bytes)
    {
        const uint32_t word = uint32_t(bytes[0]) << 24 | uint32_t(bytes[1]) << 16 |
                              uint32_t(bytes[2]) << 8 | bytes[3];
        return std::bit_cast<float>(word);
    }

    ParticleVisual base_{};
    std::array<SampledCurve, 4> curves_{};
    unsigned count_ = 0;
};

}
