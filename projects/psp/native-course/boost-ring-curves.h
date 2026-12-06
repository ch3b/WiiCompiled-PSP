#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <span>

namespace BoostEffects {

// Literal, normalized 0xAC keys authored by rk_miniTurbo1T. NW4R
// AnimCurveExecuteF32 and AnimCurveExecuteU8 use these cubic coefficients.
class RingCurve {
public:
    bool Bind(std::span<const uint8_t> data, bool scale)
    {
        *this = {};
        const unsigned channels = scale ? 2 : 1;
        const unsigned stride = scale ? 20 : 14;
        const unsigned offset = scale ? 24 : 3;
        const unsigned count = scale ? 2 : 3;
        if (data.size() != 36 + count * stride + (scale ? 0 : 2) || data[0] != 0xac || data[1] != offset ||
            data[2] != (scale ? 3 : 0) || data[3] != (scale ? 3 : 1) ||
            data[4] != (scale ? 0x84 : 0x80) || data[5] != 1 || Half(data, 8) != 8 ||
            Half(data, 32) != count) return false;
        unsigned previous = 0;
        for (unsigned i = 0; i < count; ++i) {
            const auto key = data.subspan(36 + i * stride, stride);
            const unsigned frame = Half(key, 0);
            if ((i ? frame <= previous : frame != 0) || frame >= 8 || key[2] || key[3])
                return false;
            for (unsigned channel = 0; channel < channels; ++channel)
                if ((key[4 + channel] & 3) != 1 || key[4 + channel] > 13) return false;
            previous = frame;
        }
        data_ = data.subspan(36, count * stride);
        scale_ = scale;
        return true;
    }

    float Sample(unsigned age, unsigned life, unsigned channel = 0) const
    {
        if (data_.empty() || channel > unsigned(scale_)) return 0.f;
        const unsigned stride = scale_ ? 20 : 14;
        const float frame = life <= 1 ? 7.f :
            std::min(float(age) * (7.f / float(life - 1)), 7.f);
        auto left = data_.first(stride);
        for (unsigned offset = stride; offset < data_.size(); offset += stride) {
            const auto right = data_.subspan(offset, stride);
            if (frame < Half(right, 0)) {
                const float start = Half(left, 0), end = Half(right, 0);
                return Interpolate(Value(left, channel), Value(right, channel),
                                   (frame - start) / (end - start), left[4 + channel]);
            }
            left = right;
        }
        return Value(left, channel);
    }

private:
    static unsigned Half(std::span<const uint8_t> data, unsigned at)
    {
        return unsigned(data[at]) << 8 | data[at + 1];
    }

    float Value(std::span<const uint8_t> key, unsigned channel) const
    {
        if (!scale_) return key[12];
        const unsigned at = 12 + 4 * channel;
        return std::bit_cast<float>(uint32_t(Half(key, at)) << 16 | Half(key, at + 2));
    }

    static float Interpolate(float from, float to, float t, unsigned flags)
    {
        if (flags == 1) return from + t * (t * ((3.f - 2.f * t) * (to - from)));
        const float outSlope = flags & 8 ? 1.5f : 0.f;
        const float inSlope = flags & 4 ? 1.5f : 0.f;
        const float quadratic = (3.f - 2.f * outSlope - inSlope) * t;
        const float cubic = (outSlope + inSlope - 2.f) * t * t;
        return from + (t * (to - from)) * (outSlope + quadratic + cubic);
    }

    std::span<const uint8_t> data_;
    bool scale_ = false;
};

}
