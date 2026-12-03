#pragma once

#include <egg/math/Vector.hh>

#include <cstdint>
#include <limits>

namespace Kinoko::System {

struct CpuRouteTarget {
    EGG::Vector3f position;
    std::uint8_t nextPoint;
    std::uint8_t currentPoint;
    std::uint8_t previousPoint;
};

// Source 8073C03C uses the direction after adding its offset to position.
inline bool CpuTargetPlaneContains(const EGG::Vector3f &position,
        const EGG::Vector3f &offset, const EGG::Vector3f &kartPosition) {
    constexpr float epsilon = std::numeric_limits<float>::epsilon();
    const auto direction = (position + offset) - position;
    if (direction.squaredLength() <= epsilon) {
        return false;
    }
    const float projection = direction.dot(kartPosition - position);
    return !(projection < 0.0f);
}

// Source 8073BD50. The point indices, in source field order, and mode come from the active route strategy.
template <typename ReadPoint>
inline bool CpuKeepRouteTarget(const CpuRouteTarget &target, unsigned mode, float distance,
        float nearDistance, const EGG::Vector3f &kartPosition, ReadPoint readPoint) {
    if (distance < nearDistance) {
        return true;
    }

    const auto current = readPoint(target.currentPoint);
    auto direction = readPoint(target.nextPoint) - current;
    const auto forward = current - readPoint(target.previousPoint);
    direction.normalise2();
    switch (mode) {
    case 1: {
        constexpr float epsilon = std::numeric_limits<float>::epsilon();
        if (!(forward.squaredLength() <= epsilon)) {
            auto normalizedForward = forward;
            normalizedForward.normalise2();
            direction += normalizedForward;
            if (direction.squaredLength() <= epsilon) {
                direction = normalizedForward;
            }
        }
        break;
    }
    case 2:
        break;
    default:
        return false;
    }
    return CpuTargetPlaneContains(target.position, direction, kartPosition);
}

} // namespace Kinoko::System
