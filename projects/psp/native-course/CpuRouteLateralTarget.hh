#pragma once

#include <egg/math/Vector.hh>

#include <algorithm>
#include <cmath>
#include <limits>

namespace Kinoko::System {

// Source 8073D6EC. It tests the incoming span in XZ, but normalizes in 3D.
[[nodiscard]] inline float CpuRouteCornerTurn(const EGG::Vector3f &previousPoint,
        const EGG::Vector3f &currentPoint, const EGG::Vector3f &nextPoint,
        const EGG::Vector3f &worldUp) {
    auto incoming = currentPoint - previousPoint;
    auto outgoing = nextPoint - currentPoint;
    const auto turnNormal = worldUp.cross(incoming);
    if (!(incoming.x * incoming.x + incoming.z * incoming.z <=
            std::numeric_limits<float>::epsilon())) {
        incoming.normalise2();
    }
    outgoing.normalise2();

    const float cosine = std::clamp(incoming.dot(outgoing), -1.0f, 1.0f);
    const float angle = EGG::Mathf::acos(cosine);
    return turnNormal.dot(outgoing) > 0.0f ? -angle : angle;
}

// Source 8073D98C. The world-up vector is read by the original from 80384BD0.
[[nodiscard]] inline EGG::Vector3f CpuRouteLateralTarget(const EGG::Vector3f &currentPoint,
        const EGG::Vector3f &nextPoint, const EGG::Vector3f &worldUp,
        float turn, float width, float lateral, float turnBias) {
    constexpr float TurnThreshold = 0.3f;
    auto forward = nextPoint - currentPoint;
    forward.normalise2();
    auto right = forward.cross(worldUp);
    right.normalise2();

    if (const float magnitude = std::fabs(turn); magnitude >= TurnThreshold) {
        const float signedBias = turn > 0.0f ? turnBias : -turnBias;
        const float centerWeight = 1.0f - std::fabs(turnBias);
        lateral = width * signedBias + lateral * centerWeight;
    }

    return currentPoint + right * lateral;
}

} // namespace Kinoko::System
