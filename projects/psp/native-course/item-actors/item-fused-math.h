#pragma once

#if defined(__PSP__)
#include "egg/math/Math.hh"
#else
#include <cmath>
#endif

namespace KartItem {

inline float FusedMultiplyAdd(float x, float y, float z)
{
#if defined(__PSP__)
    return Kinoko::EGG::Mathf::fma(x, y, z);
#else
    return std::fma(x, y, z);
#endif
}

}
