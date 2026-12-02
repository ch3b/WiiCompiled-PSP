#pragma once

#include "tube-segment.h"
#include "egg/math/Matrix.hh"

#include <array>
#include <cstdint>

namespace RaceFx {

struct TubeRingParticle {
    TubeVector position, rotation, priorAxis;
    float sizeX, sizeY, scaleX, scaleY;
    std::array<std::uint8_t, 3> rotationOffset;
    unsigned shrinkAge;
};

struct TubeRingMaterial {
    TubeVector rotation;
    float scaleX, scaleY;
    unsigned shrinkThreshold;
    int shrinkPercent;
    unsigned stripeWidthMode;
};

// PAL 80044B40 builds the source's tube frame from the selected ahead
// calculation and the previous or initial axis. The caller retains the
// updated per-particle axis for the next connection.
inline TubeRing BuildTubeRing(TubeRingParticle& particle, const TubeRingMaterial& material,
                              const TubeVector& ahead, const TubeVector& initialAxis,
                              const TubeVector& fallbackTangent, bool useInitialAxis,
                              float pivotX, float pivotY, float textureV)
{
    using Kinoko::EGG::Mathf::fma;
    using Kinoko::EGG::Matrix34f;
    constexpr float Epsilon = 0x1p-23f;
    const auto cross = [](const TubeVector& a, const TubeVector& b) {
        return TubeVector{fma(a.y, b.z, -(b.y * a.z)), -fma(a.x, b.z, -(b.x * a.z)),
                          -fma(a.y, b.x, -(b.y * a.x))};
    };
    auto tangent = cross(ahead, useInitialAxis ? initialAxis : particle.priorAxis);
    const float tangentSquared = fma(tangent.x, tangent.x, tangent.y * tangent.y) + tangent.z * tangent.z;
    if (tangentSquared < Epsilon) tangent = fallbackTangent;
    else tangent *= Kinoko::EGG::Mathf::frsqrt(tangentSquared);
    auto bitangent = cross(tangent, ahead);
    const float bitangentSquared = fma(bitangent.x, bitangent.x, bitangent.y * bitangent.y) + bitangent.z * bitangent.z;
    if (bitangentSquared >= Epsilon)
        bitangent *= Kinoko::EGG::Mathf::frsqrt(bitangentSquared);
    particle.priorAxis = bitangent;

    float radiusX = particle.sizeX * particle.scaleX;
    float radiusY;
    switch (material.stripeWidthMode) {
    case 1: radiusY = particle.sizeX * particle.scaleY; break;
    case 2: radiusY = particle.sizeY * particle.scaleX; break;
    case 3: radiusY = particle.sizeX * particle.scaleX; break;
    default: radiusY = particle.sizeY * particle.scaleY; break;
    }
    if (particle.shrinkAge != 255u && particle.shrinkAge < material.shrinkThreshold) {
        const int percent = material.shrinkPercent +
            ((100 - material.shrinkPercent) * int(particle.shrinkAge)) / int(material.shrinkThreshold);
        const float shrink = 0.01f * float(percent);
        radiusX *= shrink;
        radiusY *= shrink;
    }
    radiusX *= material.scaleX;
    radiusY *= material.scaleY;

    constexpr float RotationQuantizeRad = 0x1.921fb6p-6f;
    constexpr float RadiansToIndex = 0x1.45f306p+5f;
    float rotation = particle.rotation.y;
    if (particle.rotationOffset[1])
        rotation += RotationQuantizeRad * float(particle.rotationOffset[1]);
    rotation += material.rotation.y;
    const auto [sine, cosine] = Kinoko::EGG::Mathf::SinCosFIdx(rotation * RadiansToIndex);
    const float cosX = cosine * radiusX, sinX = sine * radiusX;
    const float cosY = cosine * radiusY, sinY = sine * radiusY;
    Matrix34f base, rotateAndScale;
    base.setBase(0, tangent);
    base.setBase(1, ahead);
    base.setBase(2, bitangent);
    base.setBase(3, particle.position);
    rotateAndScale.setBase(0, {cosX, 0.0f, sinX});
    rotateAndScale.setBase(1, {0.0f, 1.0f, 0.0f});
    rotateAndScale.setBase(2, {-sine * radiusY, 0.0f, cosY});
    rotateAndScale.setBase(3, {(pivotX - pivotX * cosX) + pivotY * sinY, 0.0f,
                              (pivotY - pivotX * sinX) - pivotY * cosY});
    const auto frame = base.multiplyTo(rotateAndScale);
    const auto axis = [&](const TubeVector& selector) {
        const auto x = frame.base(0) * selector.x;
        const auto y = frame.base(1) * selector.y;
        const auto z = frame.base(2) * selector.z;
        return z + (x + y);
    };
    return {frame.base(3), axis({1.0f, 0.0f, 0.0f}), axis({0.0f, 0.0f, 1.0f}), textureV};
}

}
