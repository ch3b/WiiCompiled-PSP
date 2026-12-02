#pragma once

#include "egg/math/Math.hh"

#include <algorithm>
#include <bit>
#include <cstdint>

namespace RaceFx {

enum class DriverKeyFormat {
    Packed32,
    Fixed48,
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

}

// WiiCompiled PAL CHR0 FVS32 (80054270) and FVS48 (800540F0).
// Data starts at the original channel header. The caller validates its size
// and nonempty keys at load time and supplies a finite animation frame.
template<DriverKeyFormat Format>
float SampleSparseDriverCurve(const std::uint8_t* curve, float frame)
{
    using namespace DriverCurveDetail;
    using Kinoko::EGG::Mathf::finv;
    using Kinoko::EGG::Mathf::fma;
    using Kinoko::EGG::Mathf::fms;
    using DriverKey = Key<Format>;

    const auto key = [curve](int index) { return DriverKey(curve + 16 + index * DriverKey::stride); };
    const auto keyFrame = [](DriverKey k) { return k.Frame() / DriverKey::framesPerUnit; };
    const float gain = ReadFloat(curve + 8);
    const float base = ReadFloat(curve + 12);
    const auto value = [gain, base](DriverKey k) { return fma(gain, k.Value(), base); };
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

    const float frameOffset = frame - leftFrame;
    const float inverseSpan = finv(keyFrame(right) - leftFrame);
    const float t = frameOffset * inverseSpan;
    const float tMinusOne = fms(frameOffset, inverseSpan, 1.0f);
    const float tangent = fma(tMinusOne, left.Slope(), t * right.Slope());
    const float curveWeight = t * (fms(2.0f, t, 3.0f) * (leftValue - value(right)));
    return fma(frameOffset * tMinusOne, tangent, fma(t, curveWeight, leftValue));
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
