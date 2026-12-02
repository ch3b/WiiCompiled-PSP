#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace RaceFx {

namespace SmokeCurve {

inline std::uint16_t Read16(const std::uint8_t* bytes)
{
    return (std::uint16_t(bytes[0]) << 8) | bytes[1];
}

inline std::uint32_t Read32(const std::uint8_t* bytes)
{
    return (std::uint32_t(Read16(bytes)) << 16) | Read16(bytes + 2);
}

inline std::span<const std::uint8_t> EmitterParameters(std::span<const std::uint8_t> emitter)
{
    if (emitter.size() < 8)
        return {};
    const auto bytes = Read32(emitter.data() + 4);
    return bytes <= emitter.size() - 8 ? emitter.subspan(8, bytes) : std::span<const std::uint8_t>{};
}

inline std::span<const std::uint8_t> FindCurve(
    std::span<const std::uint8_t> emitter, unsigned command, unsigned parameter, bool emitterCurve)
{
    const auto parameters = EmitterParameters(emitter);
    if (parameters.empty())
        return {};

    // REFF's emitter and particle parameter blocks precede two index tables.
    emitter = emitter.subspan(8 + parameters.size());
    if (emitter.size() < 4 || Read32(emitter.data()) > emitter.size() - 4)
        return {};
    emitter = emitter.subspan(4 + Read32(emitter.data()));
    if (emitter.size() < 8)
        return {};
    const auto particleCount = Read16(emitter.data());
    const std::size_t particleIndexSize = 4 + 8 * particleCount;
    if (particleIndexSize > emitter.size() - 4)
        return {};
    const auto* particleLengths = emitter.data() + 4 + 4 * particleCount;
    emitter = emitter.subspan(particleIndexSize);
    const auto emitterCount = Read16(emitter.data());
    const std::size_t emitterIndexSize = 4 + 8 * emitterCount;
    if (emitterIndexSize > emitter.size())
        return {};
    const auto* emitterLengths = emitter.data() + 4 + 4 * emitterCount;
    emitter = emitter.subspan(emitterIndexSize);
    const std::size_t count = emitterCurve ? emitterCount : particleCount;
    const auto* lengths = emitterCurve ? emitterLengths : particleLengths;
    if (emitterCurve) {
        for (unsigned i = 0; i < particleCount; ++i) {
            const auto size = Read32(particleLengths + 4 * i);
            if (size < 32 || size > emitter.size())
                return {};
            emitter = emitter.subspan(size);
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto size = Read32(lengths + 4 * i);
        if (size < 32 || size > emitter.size())
            return {};
        if (emitter[1] == parameter && emitter[2] == command)
            return emitter.first(size);
        emitter = emitter.subspan(size);
    }
    return {};
}

inline std::span<const std::uint8_t> FindParticleCurve(
    std::span<const std::uint8_t> emitter, unsigned command, unsigned parameter)
{
    return FindCurve(emitter, command, parameter, false);
}

inline std::span<const std::uint8_t> FindEmitterCurve(
    std::span<const std::uint8_t> emitter, unsigned command, unsigned parameter)
{
    return FindCurve(emitter, command, parameter, true);
}

// AnimCurveExecuteU8 and AnimCurveExecuteF32 scale age by this factor
// at PAL 80029F1C, 8002B1D0 and 8002EA58.
inline float Frame(std::uint32_t age, std::uint16_t lifetime, float end)
{
    const auto ageLimit = static_cast<std::uint32_t>(lifetime) - 1;
    return lifetime == 1 ? end :
        std::min(static_cast<float>(age) * (end / static_cast<float>(ageLimit)), end);
}

// Range seed and byte mixing used by the keyed REFF evaluators.
inline unsigned RangeSeed(std::uint16_t salt, std::uint16_t index, std::uint32_t seed,
                          std::uint32_t cycle)
{
    const std::uint32_t random = index * 923834343u + salt * 816267667u +
        seed * 1065481781u + cycle * 506153u + 311123u;
    const auto byte2 = ((random >> 8) ^ random) & 255;
    const auto byte1 = ((random >> 16) ^ byte2) & 255;
    const auto byte0 = (random >> 24) ^ byte1;
    return (byte0 << 24) | (byte1 << 16) | (byte2 << 8) | (random & 255);
}

inline float EaseChange(float t, float delta, unsigned shape)
{
    if (shape == 1)
        return t * (t * ((3.0f - 2.0f * t) * delta));
    const float start = shape & 8 ? 1.5f : 0.0f;
    const float end = shape & 4 ? 1.5f : 0.0f;
    const float cubic = t * (t * ((start + end) - 2.0f));
    const float quadratic = t * (3.0f + (-2.0f * start - end));
    return (t * delta) * (start + (cubic + quadratic));
}

}

// Single-channel, lifetime-normalized REFF opacity used by the three exhaust
// emitters. Keep the source REFF payload alive for the lifetime of this view.
class SmokeAlpha {
public:
    bool BindEmitter(std::span<const std::uint8_t> emitter)
    {
        *this = {};
        return Bind(SmokeCurve::FindParticleCurve(emitter, 0, 3));
    }

    std::uint8_t Sample(std::uint32_t age, std::uint16_t lifetime, std::uint32_t seed) const
    {
        if (keys_.empty())
            return 0;

        const float frame = SmokeCurve::Frame(age, lifetime, endFrame_);
        const auto* left = keys_.data();
        if (frame <= SmokeCurve::Read16(left))
            return Value(left, seed);
        for (std::size_t offset = RecordSize; offset < keys_.size(); offset += RecordSize) {
            const auto* right = keys_.data() + offset;
            if (frame < SmokeCurve::Read16(right))
                return Interpolate(left, right, frame, seed);
            left = right;
        }
        return Value(left, seed);
    }

private:
    bool Bind(std::span<const std::uint8_t> bytes)
    {
        if (bytes.size() < 32 || bytes[0] != 0xac || bytes[1] != 3 || bytes[2] != 0 ||
            bytes[3] != 1 || bytes[4] != 0x80 || bytes[5] != 1)
            return false;

        const auto keySize = SmokeCurve::Read32(bytes.data() + 12);
        const auto rangeSize = SmokeCurve::Read32(bytes.data() + 16);
        if (SmokeCurve::Read32(bytes.data() + 20) || SmokeCurve::Read32(bytes.data() + 24) || SmokeCurve::Read32(bytes.data() + 28))
            return false;
        if (keySize < 4 || keySize > bytes.size() - 32)
            return false;
        const auto frameCount = SmokeCurve::Read16(bytes.data() + 8);
        const auto salt = SmokeCurve::Read16(bytes.data() + 6);
        bytes = bytes.subspan(32);
        if (rangeSize != bytes.size() - keySize)
            return false;

        const auto count = SmokeCurve::Read16(bytes.data());
        const auto* keys = bytes.data() + 4;
        const auto ranges = bytes.subspan(keySize, rangeSize);
        if (count == 0 || frameCount < 2 || keySize != ((4 + RecordSize * count + 3) & ~std::size_t(3)) ||
            ranges.size() < 4 || ranges.size() != ((4u + 2u * SmokeCurve::Read16(ranges.data()) + 3u) & ~3u))
            return false;
        for (unsigned i = 0; i < count; ++i) {
            const auto* key = keys + RecordSize * i;
            const auto frame = SmokeCurve::Read16(key);
            if (frame >= frameCount || (i && SmokeCurve::Read16(key - RecordSize) >= frame))
                return false;
            if (key[2] > 1 || (key[2] == 1 && SmokeCurve::Read16(key + 12) >= SmokeCurve::Read16(ranges.data())))
                return false;
        }

        salt_ = salt;
        endFrame_ = frameCount - 1;
        keys_ = {keys, RecordSize * count};
        ranges_ = ranges;
        return true;
    }

    static constexpr std::size_t RecordSize = 14;

    std::uint8_t Value(const std::uint8_t* key, std::uint32_t seed) const
    {
        const auto kind = key[2];
        if (kind == 0)
            return key[12];

        const auto index = SmokeCurve::Read16(key + 12);
        const auto random = SmokeCurve::RangeSeed(salt_, index, seed, 0);
        const auto* pair = ranges_.data() + 4 + 2 * index;
        const int upper = static_cast<std::int16_t>(random >> 16);
        return static_cast<std::uint8_t>(std::clamp(pair[0] + pair[1] * upper / 32768, 0, 255));
    }

    std::uint8_t Interpolate(const std::uint8_t* left, const std::uint8_t* right,
                             float frame, std::uint32_t seed) const
    {
        const float elapsed = frame - SmokeCurve::Read16(left);
        const int a = Value(left, seed);
        if (elapsed < std::numeric_limits<float>::epsilon())
            return a;
        const int b = Value(right, seed);
        const int delta = b - a;
        const auto ratio = static_cast<std::uint32_t>(65536.0f * elapsed) / (SmokeCurve::Read16(right) - SmokeCurve::Read16(left));
        const auto shape = left[4];
        switch (shape & 3) {
        case 0:
            // The original extracts the high 16 bits of the product, which
            // also gives its rounding for descending values.
            return static_cast<std::uint8_t>(a + ((ratio * static_cast<std::uint32_t>(delta)) >> 16));
        case 1: {
            const float t = static_cast<float>(ratio) / 65536.0f;
            const float result = a + SmokeCurve::EaseChange(t, delta, shape);
            return static_cast<std::uint8_t>(std::clamp(result, 0.0f, 255.0f));
        }
        case 2:
            return a;
        default:
            return 0;
        }
    }

    std::span<const std::uint8_t> keys_;
    std::span<const std::uint8_t> ranges_;
    std::uint16_t salt_ = 0;
    std::uint16_t endFrame_ = 0;
};

// Authored particle size and scale tracks from AnimCurveExecuteF32 (8002B100).
// Size is a seeded track, while scale may use pre-sampled rows or direct keys.
class SmokeDimensions {
public:
    enum class Channel { Size = 16, Scale = 24 };
    using Value = std::array<float, 2>;

    bool BindEmitter(std::span<const std::uint8_t> emitter, Channel channel)
    {
        *this = {};
        const auto bytes = SmokeCurve::FindParticleCurve(emitter, 3, static_cast<unsigned>(channel));
        if (bytes.size() < 32 || bytes[3] != 3 ||
            SmokeCurve::Read32(bytes.data() + 20) || SmokeCurve::Read32(bytes.data() + 24) ||
            SmokeCurve::Read32(bytes.data() + 28))
            return false;

        const unsigned frames = SmokeCurve::Read16(bytes.data() + 8);
        const auto keyBytes = SmokeCurve::Read32(bytes.data() + 12);
        const auto rangeBytes = SmokeCurve::Read32(bytes.data() + 16);
        auto data = bytes.subspan(32);
        if (!frames || keyBytes > data.size() || rangeBytes != data.size() - keyBytes)
            return false;

        if (bytes[0] == 0xab && channel == Channel::Scale && bytes[4] == 0x84 && bytes[5] == 1) {
            if (keyBytes != 8 * frames || rangeBytes)
                return false;
            sampled_ = data;
        } else if (bytes[0] == 0xac) {
            if (keyBytes < 4 + KeySize || (keyBytes - 4) % KeySize)
                return false;
            const unsigned count = SmokeCurve::Read16(data.data());
            const bool seeded = channel == Channel::Size &&
                (bytes[4] == 0x04 || bytes[4] == 0x14) && bytes[5] <= 1;
            const bool direct = channel == Channel::Scale && bytes[4] == 0x84 && bytes[5] == 1;
            if ((!seeded && !direct) || !count || keyBytes != 4 + KeySize * count ||
                (seeded && rangeBytes < 4 + RangeSize) || (direct && rangeBytes))
                return false;
            const auto keys = data.subspan(4, keyBytes - 4);
            const auto ranges = data.subspan(keyBytes, rangeBytes);
            const unsigned rangeCount = seeded ? SmokeCurve::Read16(ranges.data()) : 0;
            if (seeded && rangeBytes != 4 + RangeSize * rangeCount)
                return false;
            for (unsigned i = 0; i < count; ++i) {
                const auto* key = keys.data() + i * KeySize;
                const auto frame = SmokeCurve::Read16(key);
                if (frame >= frames || (i && frame <= SmokeCurve::Read16(key - KeySize)) ||
                    (seeded && (key[2] != 1 || SmokeCurve::Read16(key + 12) >= rangeCount)) ||
                    (direct && key[2] != 0))
                    return false;
            }
            keys_ = keys;
            ranges_ = ranges;
        } else {
            return false;
        }

        normalized_ = (bytes[4] & 0x80) != 0;
        salt_ = SmokeCurve::Read16(bytes.data() + 6);
        endFrame_ = frames - 1;
        return true;
    }

    Value Sample(std::uint32_t age, std::uint16_t lifetime, std::uint32_t seed) const
    {
        const float frame = normalized_ ? SmokeCurve::Frame(age, lifetime, endFrame_) :
            static_cast<float>(std::min<std::uint32_t>(age, endFrame_));
        if (!sampled_.empty()) {
            const auto* row = sampled_.data() + 8 * static_cast<unsigned>(frame);
            return {ReadFloat(row), ReadFloat(row + 4)};
        }
        if (keys_.empty())
            return {};

        const auto cycle = endFrame_ == 0 ? age : 0;
        const auto* left = keys_.data();
        if (frame <= SmokeCurve::Read16(left))
            return KeyValue(left, seed, cycle);
        for (std::size_t offset = KeySize; offset < keys_.size(); offset += KeySize) {
            const auto* right = keys_.data() + offset;
            if (frame < SmokeCurve::Read16(right))
                return Interpolate(left, right, frame, seed);
            left = right;
        }
        return KeyValue(left, seed, cycle);
    }

private:
    static constexpr std::size_t KeySize = 20;
    static constexpr std::size_t RangeSize = 16;

    static float ReadFloat(const std::uint8_t* bytes)
    {
        return std::bit_cast<float>(SmokeCurve::Read32(bytes));
    }

    Value KeyValue(const std::uint8_t* key, std::uint32_t seed, std::uint32_t cycle) const
    {
        if (key[2] == 0)
            return {ReadFloat(key + 12), ReadFloat(key + 16)};
        const auto index = SmokeCurve::Read16(key + 12);
        const auto* range = ranges_.data() + 4 + RangeSize * index;
        const float random = SmokeCurve::RangeSeed(salt_, index, seed, cycle) >> 16;
        const float x = ReadFloat(range + 4) * random;
        const float y = ReadFloat(range + 12) * random;
        return {ReadFloat(range) + x, ReadFloat(range + 8) + y};
    }

    Value Interpolate(const std::uint8_t* left, const std::uint8_t* right,
                      float frame, std::uint32_t seed) const
    {
        const float elapsed = frame - SmokeCurve::Read16(left);
        const Value a = KeyValue(left, seed, 0);
        if (elapsed < std::numeric_limits<float>::epsilon())
            return a;
        const Value b = KeyValue(right, seed, 0);
        const float t = elapsed / (SmokeCurve::Read16(right) - SmokeCurve::Read16(left));
        Value result{};
        for (unsigned i = 0; i < result.size(); ++i) {
            const auto shape = left[4 + i];
            const float delta = b[i] - a[i];
            switch (shape & 3) {
            case 0: {
                const float change = t * delta;
                result[i] = a[i] + change;
                break;
            }
            case 1: {
                const float change = SmokeCurve::EaseChange(t, delta, shape);
                result[i] = a[i] + change;
                break;
            }
            case 2:
                result[i] = a[i];
                break;
            }
        }
        return result;
    }

    std::span<const std::uint8_t> sampled_, keys_, ranges_;
    std::uint16_t salt_ = 0;
    std::uint16_t endFrame_ = 0;
    bool normalized_ = false;
};

}
