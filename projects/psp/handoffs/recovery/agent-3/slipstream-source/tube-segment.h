#pragma once

#include "egg/math/Vector.hh"

#include <array>
#include <span>

namespace RaceFx {

using TubeVector = Kinoko::EGG::Vector3f;
struct TubeRing {
    TubeVector center;
    TubeVector cosineAxis;
    TubeVector sineAxis;
    float textureV;
};

struct TubeVertex {
    TubeVector position;
    float u, v;
};

struct TubeAngle {
    float sine, cosine;
};

// Supplied PAL 80045DE0. The extra endpoint duplicates the first
// direction exactly and closes the authored strip texture seam.
inline void BuildTubeCircle(std::span<TubeAngle> circle)
{
    const unsigned sides = circle.size() - 1;
    const float degreesPerSide = 360.0f / float(sides);
    constexpr float DegreeToIndex = 0x1.6c16c2p-1f;
    circle.front() = {0.0f, 1.0f};
    for (unsigned side = 1; side < sides; ++side) {
        const float degrees = degreesPerSide * float(side);
        const auto [sine, cosine] = Kinoko::EGG::Mathf::SinCosFIdx(DegreeToIndex * degrees);
        circle[side] = {sine, cosine};
    }
    circle.back() = circle.front();
}

// Supplied PAL 80045040. The strip carries the single raw UV pair
// emitted by the source. The material applies its texture transforms.
inline void EmitTubeSegment(const TubeRing& first, const TubeRing& second,
                            std::span<const TubeAngle> circle, bool firstRingFirst,
                            std::span<TubeVertex> strip)
{
    const float textureUStep = Kinoko::EGG::Mathf::finv(float(circle.size() - 1));
    const TubeRing& a = firstRingFirst ? first : second;
    const TubeRing& b = firstRingFirst ? second : first;
    for (unsigned i = 0; i < circle.size(); ++i) {
        const auto angle = circle[i];
        const float u = textureUStep * float(i);
        const auto vertex = [&](const TubeRing& ring) {
            const auto cosine = ring.cosineAxis * angle.cosine;
            const auto sine = ring.sineAxis * angle.sine;
            return TubeVertex{(cosine + sine) + ring.center, u, ring.textureV};
        };
        strip[2*i] = vertex(a);
        strip[2*i + 1] = vertex(b);
    }
}

}
