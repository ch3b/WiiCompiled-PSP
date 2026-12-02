#pragma once

#include "egg/math/Vector.hh"

#include <array>

namespace RaceFx {

using DriverRotationBasis = std::array<Kinoko::EGG::Vector3f, 3>;

inline DriverRotationBasis FinishDriverBlendBasis(const DriverRotationBasis& accumulated,
                                                   const DriverRotationBasis& first)
{
    using Kinoko::EGG::Mathf::fma;
    using Kinoko::EGG::Vector3f;
    const auto pairedCross = [](const Vector3f& a, const Vector3f& b) {
        return Vector3f{fma(a.y, b.z, -(b.y * a.z)), -fma(a.x, b.z, -(b.x * a.z)),
                        -fma(a.y, b.x, -(b.y * a.x))};
    };
    const auto& x = accumulated[0];
    const auto z = pairedCross(x, accumulated[1]);
    // PAL AnmObjChrBlend::GetResult falls back to the first contributing
    // rotation if either of the independent basis rows degenerates.
    if (x.ps_squareMag() == 0.0f || z.ps_squareMag() == 0.0f) return first;

    const auto normalX = x.ps_normalize();
    const auto normalZ = z.ps_normalize();
    return {normalX, pairedCross(normalZ, normalX), normalZ};
}

}
