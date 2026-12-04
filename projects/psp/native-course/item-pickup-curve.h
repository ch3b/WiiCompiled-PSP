#pragma once

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <span>

namespace ItemPickup {

// Single-channel literal F32 emitter tracks used by the Lightning effects.
// AnimCurveExecuteF32 (8002B100) clamps 0x10 tracks and wraps 0x30 tracks
// at duration minus one. The authored keys use linear interpolation.
class KeyedEmitterCurve {
public:
    bool Bind(std::span<const uint8_t> resource)
    {
        *this = {};
        if (resource.size() < 36 || resource[0] != 0xac ||
            resource[2] != 11 || resource[3] != 1 ||
            (resource[4] != 0x10 && resource[4] != 0x30) || resource[5] ||
            (resource.size() - 36) % 16 != 0)
            return false;

        const unsigned duration = Read16(resource.data() + 8);
        const unsigned count = Read16(resource.data() + 32);
        if (duration < 2 || count < 2 || count != (resource.size() - 36) / 16 ||
            Read32(resource.data() + 12) != resource.size() - 32 ||
            Read32(resource.data() + 16) || Read32(resource.data() + 20) ||
            Read32(resource.data() + 24) || Read32(resource.data() + 28))
            return false;

        const auto keys = resource.subspan(36);
        unsigned previous = 0;
        for (unsigned i = 0; i < count; ++i) {
            const auto* key = keys.data() + i * 16;
            const unsigned frame = Read16(key);
            if ((i ? frame <= previous : frame != 0) || frame >= duration ||
                key[2] || key[3] || (key[4] & 3) || !std::isfinite(Value(key)))
                return false;
            previous = frame;
        }
        keys_ = keys;
        lastFrame_ = duration - 1;
        repeat_ = resource[4] == 0x30;
        offset_ = resource[1];
        return true;
    }

    unsigned Offset() const { return offset_; }

    float Sample(unsigned age) const
    {
        if (keys_.empty()) return 0.f;
        const unsigned frame = repeat_ ? age % lastFrame_ : std::min(age, lastFrame_);
        const auto* left = keys_.data();
        for (size_t offset = 16; offset < keys_.size(); offset += 16) {
            const auto* right = keys_.data() + offset;
            const unsigned end = Read16(right);
            if (frame < end) {
                const unsigned start = Read16(left);
                const float fraction = float(frame - start) / float(end - start);
                return Value(left) + fraction * (Value(right) - Value(left));
            }
            left = right;
        }
        return Value(left);
    }

private:
    static unsigned Read16(const uint8_t* word) { return unsigned(word[0]) << 8 | word[1]; }
    static uint32_t Read32(const uint8_t* word)
    {
        return uint32_t(word[0]) << 24 | uint32_t(word[1]) << 16 | uint32_t(word[2]) << 8 | word[3];
    }
    static float Value(const uint8_t* key) { return std::bit_cast<float>(Read32(key + 12)); }

    std::span<const uint8_t> keys_;
    unsigned lastFrame_ = 0, offset_ = 0;
    bool repeat_ = false;
};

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
            (resource[4] & ~0xf4) || resource[5] > 1 ||
            ((resource[4] & 0x80) && (resource[4] & 0x60)))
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
        repeat_ = resource[4] & 0x20;
        pingPong_ = resource[4] & 0x40;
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
        // AnimBakedExecuteF32 wraps at the last sample index and reflects
        // alternate cycles when bit 0x40 is set.
        if (repeat_ && last) {
            const unsigned frame = age % last;
            return pingPong_ && (age / last & 1) ? last - frame : frame;
        }
        if (!normalize_) return std::min(age, last);
        if (life <= 1 || age >= life - 1) return last;
        const float fraction = float(age) / float(life - 1);
        return unsigned(float(last) * fraction);
    }

    std::span<const uint8_t> samples_;
    unsigned frames_ = 0, stride_ = 0, scalarBytes_ = 0, offset_ = 0;
    uint8_t mask_ = 0;
    bool normalize_ = false, repeat_ = false, pingPong_ = false;
};

}
