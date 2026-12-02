#pragma once

#include "egg/math/Matrix.hh"

#include <cstdint>

namespace RaceFx {

// PAL Kart::BodyKart::UpdateMatrix 8056CE98. The u16 phase wraps on the
// write to Body+164. BSP supplies the phase increment and rumble height.
inline float StepBodyRumble(std::uint16_t& phase, std::uint16_t increment, float height, float scaleY)
{
    phase = std::uint16_t(phase + increment);
    constexpr float PhaseToIndex = 0x1p-8f; // StaticR 8089171C.
    return (Kinoko::EGG::Mathf::SinFIdx(float(phase) * PhaseToIndex) * height) * scaleY;
}

// The authored translation is postmultiplied onto the chassis pose. The
// driver's root uses the resulting chassis matrix through 80590278.
inline Kinoko::EGG::Matrix34f ApplyBodyRumble(const Kinoko::EGG::Matrix34f& base, float offset)
{
    using Kinoko::EGG::Mathf::fma;
    auto out = base;
    for (unsigned row = 0; row < 3; ++row)
        out[row, 3] = fma(1.0f, base[row, 3], base[row, 1] * offset);
    return out;
}

}
