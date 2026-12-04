#pragma once

#include <algorithm>
#include <bit>
#include <cstdint>
#include <span>

namespace ItemPickup {

// The box child emitters use 0xab sampled alpha and scale curves. The
// supplied Wii setters (8002E660 and 8002E9B0) select a row of values,
// then copy only the destination channels in the header mask.
class SampledCurve {
public:
    bool Bind(std::span<const uint8_t> resource)
    {
        *this = {};
        if (resource.size() < 32 || resource[0] != 0xab || !resource[3] ||
            (resource[2] != 0 && resource[2] != 3) ||
            (resource[4] & ~0x84) || resource[5] > 1)
            return false;

        const auto frames = unsigned(resource[8]) * 256 + resource[9];
        const auto sampleBytes = Read32(resource.data() + 12);
        const auto scalarBytes = resource[2] == 0 ? 1u : 4u;
        const auto stride = std::popcount(resource[3]) * scalarBytes;
        if (!frames || frames * stride > sampleBytes || sampleBytes > resource.size() - 32)
            return false;

        samples_ = resource.subspan(32, frames * stride);
        mask_ = resource[3];
        frames_ = frames;
        stride_ = stride;
        scalarBytes_ = scalarBytes;
        normalize_ = resource[4] & 0x80;
        offset_ = resource[1];
        return true;
    }

    unsigned Offset() const { return offset_; }

    void Sample(unsigned age, unsigned life, std::span<uint8_t> output) const
    {
        if (scalarBytes_ != 1 || output.size() < unsigned(std::bit_width(mask_))) return;
        const auto* value = samples_.data() + stride_ * Frame(age, life);
        for (unsigned channels = mask_; channels; channels &= channels - 1)
            output[std::countr_zero(channels)] = *value++;
    }

    void Sample(unsigned age, unsigned life, std::span<float> output) const
    {
        if (scalarBytes_ != 4 || output.size() < unsigned(std::bit_width(mask_))) return;
        const auto* value = samples_.data() + stride_ * Frame(age, life);
        for (unsigned channels = mask_; channels; channels &= channels - 1) {
            output[std::countr_zero(channels)] = std::bit_cast<float>(Read32(value));
            value += 4;
        }
    }

private:
    static uint32_t Read32(const uint8_t* word)
    {
        return uint32_t(word[0]) << 24 | uint32_t(word[1]) << 16 | uint32_t(word[2]) << 8 | word[3];
    }

    unsigned Frame(unsigned age, unsigned life) const
    {
        const auto last = frames_ - 1;
        if (!normalize_) return std::min(age, last);
        if (life <= 1 || age >= life - 1) return last;
        const float fraction = float(age) / float(life - 1);
        return unsigned(float(last) * fraction);
    }

    std::span<const uint8_t> samples_;
    unsigned frames_ = 0, stride_ = 0, scalarBytes_ = 0, offset_ = 0;
    uint8_t mask_ = 0;
    bool normalize_ = false;
};

}
