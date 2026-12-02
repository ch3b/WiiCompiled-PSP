#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace RaceFx {

// Single-channel, lifetime-normalized REFF opacity used by the three exhaust
// emitters. Keep the source REFF payload alive for the lifetime of this view.
class SmokeAlpha {
public:
    bool BindEmitter(std::span<const std::uint8_t> emitter)
    {
        *this = {};
        if (emitter.size() < 8)
            return false;

        // REFF's emitter and particle parameter blocks precede two index tables.
        emitter = emitter.subspan(4);
        for (unsigned i = 0; i < 2; ++i) {
            if (emitter.size() < 4 || Read32(emitter.data()) > emitter.size() - 4)
                return false;
            emitter = emitter.subspan(4 + Read32(emitter.data()));
        }
        if (emitter.size() < 4)
            return false;
        const std::size_t count = Read16(emitter.data());
        const std::size_t indexSize = 4 + 8 * count;
        if (indexSize > emitter.size() - 4)
            return false;
        const auto* lengths = emitter.data() + 4 + 4 * count;
        emitter = emitter.subspan(indexSize);
        const std::size_t emitterIndexSize = 4 + 8 * Read16(emitter.data());
        if (emitterIndexSize > emitter.size())
            return false;
        emitter = emitter.subspan(emitterIndexSize);
        for (std::size_t i = 0; i < count; ++i) {
            const auto size = Read32(lengths + 4 * i);
            if (size < 32 || size > emitter.size())
                return false;
            if (emitter[1] == 3 && emitter[2] == 0)
                return Bind(emitter.first(size));
            emitter = emitter.subspan(size);
        }
        return false;
    }

    std::uint8_t Sample(std::uint32_t age, std::uint16_t lifetime, std::uint32_t seed) const
    {
        if (keys_.empty())
            return 0;

        // AnimCurveExecuteU8 (PAL 80029F1C) maps real particle age to the
        // normalized timeline before it resolves the surrounding keys.
        const float end = endFrame_;
        const auto ageLimit = static_cast<std::uint32_t>(lifetime) - 1;
        const float frame = lifetime == 1 ? end :
            std::min(static_cast<float>(age) * (end / static_cast<float>(ageLimit)), end);
        const auto* left = keys_.data();
        if (frame <= Read16(left))
            return Value(left, seed);
        for (std::size_t offset = RecordSize; offset < keys_.size(); offset += RecordSize) {
            const auto* right = keys_.data() + offset;
            if (frame < Read16(right))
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

        const auto keySize = Read32(bytes.data() + 12);
        const auto rangeSize = Read32(bytes.data() + 16);
        if (Read32(bytes.data() + 20) || Read32(bytes.data() + 24) || Read32(bytes.data() + 28))
            return false;
        if (keySize < 4 || keySize > bytes.size() - 32)
            return false;
        const auto frameCount = Read16(bytes.data() + 8);
        const auto salt = Read16(bytes.data() + 6);
        bytes = bytes.subspan(32);
        if (rangeSize != bytes.size() - keySize)
            return false;

        const auto count = Read16(bytes.data());
        const auto* keys = bytes.data() + 4;
        const auto ranges = bytes.subspan(keySize, rangeSize);
        if (count == 0 || frameCount < 2 || keySize != ((4 + RecordSize * count + 3) & ~std::size_t(3)) ||
            ranges.size() < 4 || ranges.size() != ((4u + 2u * Read16(ranges.data()) + 3u) & ~3u))
            return false;
        for (unsigned i = 0; i < count; ++i) {
            const auto* key = keys + RecordSize * i;
            const auto frame = Read16(key);
            if (frame >= frameCount || (i && Read16(key - RecordSize) >= frame))
                return false;
            if (key[2] > 1 || (key[2] == 1 && Read16(key + 12) >= Read16(ranges.data())))
                return false;
        }

        salt_ = salt;
        endFrame_ = frameCount - 1;
        keys_ = {keys, RecordSize * count};
        ranges_ = ranges;
        return true;
    }

    static constexpr std::size_t RecordSize = 14;

    static std::uint16_t Read16(const std::uint8_t* bytes)
    {
        return (std::uint16_t(bytes[0]) << 8) | bytes[1];
    }

    static std::uint32_t Read32(const std::uint8_t* bytes)
    {
        return (std::uint32_t(Read16(bytes)) << 16) | Read16(bytes + 2);
    }

    std::uint8_t Value(const std::uint8_t* key, std::uint32_t seed) const
    {
        const auto kind = key[2];
        if (kind == 0)
            return key[12];

        const auto index = Read16(key + 12);
        // Range RNG and byte mixing from PAL 8002A320 and 8002A730.
        std::uint32_t random = index * 923834343u + salt_ * 816267667u +
            seed * 1065481781u + 311123u;
        const auto byte2 = ((random >> 8) ^ random) & 255;
        const auto byte1 = ((random >> 16) ^ byte2) & 255;
        const auto byte0 = (random >> 24) ^ byte1;
        random = (byte0 << 24) | (byte1 << 16) | (byte2 << 8) | (random & 255);

        const auto* pair = ranges_.data() + 4 + 2 * index;
        const int upper = static_cast<std::int16_t>(random >> 16);
        return static_cast<std::uint8_t>(std::clamp(pair[0] + pair[1] * upper / 32768, 0, 255));
    }

    std::uint8_t Interpolate(const std::uint8_t* left, const std::uint8_t* right,
                             float frame, std::uint32_t seed) const
    {
        const float elapsed = frame - Read16(left);
        const int a = Value(left, seed);
        if (elapsed < std::numeric_limits<float>::epsilon())
            return a;
        const int b = Value(right, seed);
        const int delta = b - a;
        const auto ratio = static_cast<std::uint32_t>(65536.0f * elapsed) / (Read16(right) - Read16(left));
        const auto shape = left[4];
        switch (shape & 3) {
        case 0:
            // The original extracts the high 16 bits of the product, which
            // also gives its rounding for descending values.
            return static_cast<std::uint8_t>(a + ((ratio * static_cast<std::uint32_t>(delta)) >> 16));
        case 1: {
            const float t = static_cast<float>(ratio) / 65536.0f;
            if (shape == 1)
                return static_cast<std::uint8_t>(a + t * (t * ((3.0f - 2.0f * t) * delta)));
            const float start = shape & 8 ? 1.5f : 0.0f;
            const float end = shape & 4 ? 1.5f : 0.0f;
            const float cubic = t * (t * ((start + end) - 2.0f));
            const float quadratic = t * (3.0f + (-2.0f * start - end));
            const float result = a + (t * delta) * (start + (cubic + quadratic));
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

}
