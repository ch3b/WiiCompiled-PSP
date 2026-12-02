#pragma once

namespace RaceFx {

// GX TEV add, zero bias, unit scale. Authored particle colors and IA8
// texture channels reach the combiner as unsigned bytes.
constexpr unsigned MixParticleTev(unsigned low, unsigned high, unsigned factor)
{
    const unsigned fraction = factor + (factor >> 7);
    return (low * (256 - fraction) + high * fraction + 128) >> 8;
}

}
