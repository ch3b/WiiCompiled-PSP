#pragma once

#include "egg/math/Math.hh"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

namespace RaceFx {

enum class DriverKeyFormat {
    Packed32,
    Fixed48,
    Float96,
};

namespace DriverCurveDetail {

inline std::uint16_t Read16(const std::uint8_t* bytes)
{
    return (std::uint16_t(bytes[0]) << 8) | bytes[1];
}

inline std::uint32_t Read32(const std::uint8_t* bytes)
{
    return (std::uint32_t(Read16(bytes)) << 16) | Read16(bytes + 2);
}

inline float ReadFloat(const std::uint8_t* bytes)
{
    return std::bit_cast<float>(Read32(bytes));
}

template<DriverKeyFormat Format>
struct Key;

template<>
struct Key<DriverKeyFormat::Packed32> {
    static constexpr int stride = 4;
    static constexpr float framesPerUnit = 1.0f;

    std::uint32_t packed;
    explicit Key(const std::uint8_t* bytes) : packed(Read32(bytes)) {}
    int Frame() const { return packed >> 24; }
    float Value() const { return (packed >> 12) & 0xfff; }
    float Slope() const { return (int((packed & 0xfff) ^ 0x800) - 0x800) * 0x1p-5f; }
};

template<>
struct Key<DriverKeyFormat::Fixed48> {
    static constexpr int stride = 6;
    static constexpr float framesPerUnit = 32.0f;

    const std::uint8_t* bytes;
    explicit Key(const std::uint8_t* data) : bytes(data) {}
    int Frame() const { return std::bit_cast<std::int16_t>(Read16(bytes)); }
    float Value() const { return Read16(bytes + 2); }
    float Slope() const { return std::bit_cast<std::int16_t>(Read16(bytes + 4)) * 0x1p-8f; }
};

template<>
struct Key<DriverKeyFormat::Float96> {
    static constexpr int stride = 12;

    const std::uint8_t* bytes;
    explicit Key(const std::uint8_t* data) : bytes(data) {}
    float Frame() const { return ReadFloat(bytes); }
    float Value() const { return ReadFloat(bytes + 4); }
    float Slope() const { return ReadFloat(bytes + 8); }
};

inline float Interpolate(float frameOffset, float span, float leftValue, float rightValue,
                         float leftSlope, float rightSlope)
{
    // The Wii's scalar and paired operations round to float once. A
    // separately rounded double intermediate can double-round at a tie.
    const float reciprocal = Kinoko::EGG::Mathf::fres(span);
    const float inverseSpan = std::fma(-span, reciprocal * reciprocal, reciprocal + reciprocal);
    const float t = frameOffset * inverseSpan;
    const float tMinusOne = std::fma(frameOffset, inverseSpan, -1.0f);
    const float tangent = std::fma(tMinusOne, leftSlope, t * rightSlope);
    const float curveWeight = t * (std::fma(2.0f, t, -3.0f) * (leftValue - rightValue));
    return std::fma(frameOffset * tMinusOne, tangent, std::fma(t, curveWeight, leftValue));
}

}

// WiiCompiled PAL CHR0 FVS32 (80054270) and FVS48 (800540F0).
// Data starts at the original channel header. The caller validates its size
// and nonempty keys at load time and supplies a finite animation frame.
template<DriverKeyFormat Format>
float SampleSparseDriverCurve(const std::uint8_t* curve, float frame)
{
    using namespace DriverCurveDetail;
    using DriverKey = Key<Format>;

    const auto key = [curve](int index) { return DriverKey(curve + 16 + index * DriverKey::stride); };
    const auto keyFrame = [](DriverKey k) { return k.Frame() / DriverKey::framesPerUnit; };
    const float gain = ReadFloat(curve + 8);
    const float base = ReadFloat(curve + 12);
    const auto value = [gain, base](DriverKey k) { return std::fma(gain, k.Value(), base); };
    const int count = Read16(curve);
    const float firstFrame = keyFrame(key(0));
    if (frame <= firstFrame)
        return value(key(0));
    if (frame >= keyFrame(key(count - 1)))
        return value(key(count - 1));

    const float offset = (frame - firstFrame) * float(count);
    const float guess = ReadFloat(curve + 4) * offset;
    int index = int(std::clamp(guess, 0.0f, float(count - 1)));
    const int quantizedFrame = int(frame * DriverKey::framesPerUnit);
    while (quantizedFrame < key(index).Frame())
        --index;
    while (key(index + 1).Frame() <= quantizedFrame)
        ++index;

    const DriverKey left = key(index);
    const DriverKey right = key(index + 1);
    const float leftFrame = keyFrame(left);
    const float leftValue = value(left);
    if (frame == leftFrame)
        return leftValue;

    return Interpolate(frame - leftFrame, keyFrame(right) - leftFrame, leftValue, value(right),
                       left.Slope(), right.Slope());
}

// PAL FVS96 (80053FB0) compares full frame floats and stores the value
// and slope directly. It uses the same cubic interpolation after search.
inline float SampleFloatDriverCurve(const std::uint8_t* curve, float frame)
{
    using namespace DriverCurveDetail;
    using DriverKey = Key<DriverKeyFormat::Float96>;
    const auto key = [curve](int index) { return DriverKey(curve + 8 + index * DriverKey::stride); };
    const int count = Read16(curve);
    const float first = key(0).Frame();
    if (frame <= first)
        return key(0).Value();
    if (frame >= key(count - 1).Frame())
        return key(count - 1).Value();

    const float guess = ReadFloat(curve + 4) * ((frame - first) * float(count));
    int index = int(std::clamp(guess, 0.0f, float(count - 1)));
    while (frame < key(index).Frame())
        --index;
    while (key(index + 1).Frame() <= frame)
        ++index;

    const auto left = key(index);
    if (frame == left.Frame())
        return left.Value();
    const auto right = key(index + 1);
    return Interpolate(frame - left.Frame(), right.Frame() - left.Frame(), left.Value(), right.Value(),
                       left.Slope(), right.Slope());
}

// WiiCompiled PAL CHR0 CV8 rotation (800546A4–80054990). The channel
// contains a sample at the clip's final frame, so that index is inclusive.
inline float SampleByteDriverCurve(const std::uint8_t* curve, std::uint16_t finalFrame, float frame)
{
    using Kinoko::EGG::Mathf::fma;
    const float gain = DriverCurveDetail::ReadFloat(curve);
    const float base = DriverCurveDetail::ReadFloat(curve + 4);
    const auto sample = [curve, gain, base](int index) { return fma(gain, curve[8 + index], base); };
    if (frame <= 0.0f)
        return sample(0);
    if (frame >= finalFrame)
        return sample(finalFrame);

    const int index = int(frame);
    const float fraction = frame - float(index);
    const float first = sample(index);
    return fraction == 0.0f ? first : fma(fraction, sample(index + 1) - first, first);
}

}
