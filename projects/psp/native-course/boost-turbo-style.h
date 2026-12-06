#pragma once

#include "item-pickup-particle.h"

namespace BoostEffects {

class TurboStyle {
public:
    bool Bind(const ItemPickup::EmitterRecord& emitter)
    {
        const auto particle = emitter.ParticleParameters();
        if (particle.size() < 32) return false;
        std::copy_n(particle.begin(), base_.colors.size(), base_.colors.begin());
        for (unsigned axis = 0; axis < 2; ++axis) {
            base_.size[axis] = ItemPickup::ReadFloat(particle.data() + 16 + 4 * axis);
            base_.scale[axis] = ItemPickup::ReadFloat(particle.data() + 24 + 4 * axis);
        }
        return size_.Bind(emitter.ParticleCurve(3)) && size_.Offset() == 16 &&
               scale_.Bind(emitter.ParticleCurve(5)) && scale_.Offset() == 24 &&
               alpha_.Bind(emitter.ParticleCurve(6)) && alpha_.Offset() == 3;
    }

    ItemPickup::ParticleVisual Sample(unsigned age, float birthScale) const
    {
        constexpr unsigned Life = 8;
        auto out = base_;
        size_.Sample(age, Life, std::span(out.size));
        scale_.Sample(age, Life, std::span(out.scale));
        alpha_.Sample(age, Life, std::span(out.colors).subspan(3));
        for (auto& scale : out.scale) scale *= birthScale;
        return out;
    }

private:
    ItemPickup::ParticleVisual base_{};
    ItemPickup::SampledCurve size_, scale_, alpha_;
};

}
