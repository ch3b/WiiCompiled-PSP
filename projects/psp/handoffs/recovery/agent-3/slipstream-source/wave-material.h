#pragma once

#include "race-particle-tev.h"

#include <array>

namespace RaceFx {

using ParticleColor = std::array<unsigned, 4>;

inline ParticleColor ComposeSlipstreamPreview(const ParticleColor& c0, const ParticleColor& c1,
                                               const ParticleColor& wave)
{
    ParticleColor out{};
    for (unsigned channel = 0; channel < 3; ++channel)
        out[channel] = MixParticleTev(c0[channel], c1[channel], wave[channel]);
    out[3] = MixParticleTev(0, c0[3], wave[3]);
    return out;
}

inline ParticleColor ComposeSlipstreamRelease(const ParticleColor& c0, const ParticleColor& c1,
                                               const ParticleColor& c2, const ParticleColor& wave0,
                                               const ParticleColor& wave1)
{
    auto out = ComposeSlipstreamPreview(c0, c1, wave0);
    for (unsigned channel = 0; channel < 3; ++channel)
        out[channel] = MixParticleTev(c2[channel], out[channel], wave1[channel]);
    out[3] = MixParticleTev(0, out[3], wave1[3]);
    return out;
}

}
