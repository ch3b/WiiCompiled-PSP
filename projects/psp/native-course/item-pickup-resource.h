#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <span>

namespace ItemPickup {

enum class EmitterKind { Root, Chips, Shards };

// nw4r::ef shares this update for the system's emitter seed, the
// emitter's particle seed, and the emission form's floating-point draws.
constexpr uint16_t NextEffectSeed(uint32_t& seed)
{
    seed = seed * 214013u + 2531011u;
    return uint16_t(seed >> 16);
}

inline float NextRandom(uint32_t& seed)
{
    return float(NextEffectSeed(seed)) / 65536.f;
}

class EmitterRecord {
public:
    bool Bind(std::span<const uint8_t> record)
    {
        *this = {};
        if (record.size() < 8) return false;
        const auto emitterSize = Read32(record.data() + 4);
        if (emitterSize < 140 || emitterSize > record.size() - 8) return false;
        auto tail = record.subspan(8 + emitterSize);
        if (tail.size() < 4) return false;
        const auto particleSize = Read32(tail.data());
        if (particleSize < 48 || particleSize > tail.size() - 4) return false;
        const auto particle = tail.subspan(4, particleSize);
        tail = tail.subspan(4 + particleSize);

        // BreffRelocate (80035950) patches a pointer array followed by the
        // lengths for each curve group. The source pointers are not needed.
        const auto particleIndex = ReadCurveIndex(tail);
        const auto emitterIndex = ReadCurveIndex(tail);
        if (!particleIndex.valid || !emitterIndex.valid) return false;
        size_t particleCurveBytes = 0, emitterCurveBytes = 0;
        if (!CurveBytes(particleIndex.lengths, tail.size(), particleCurveBytes) ||
            !CurveBytes(emitterIndex.lengths, tail.size() - particleCurveBytes, emitterCurveBytes) ||
            particleCurveBytes + emitterCurveBytes != tail.size()) return false;

        emitter_ = record.subspan(8, emitterSize);
        particle_ = particle;
        lengths_ = particleIndex.lengths;
        curves_ = tail.first(particleCurveBytes);
        initialCount_ = particleIndex.initialCount;
        emitterLengths_ = emitterIndex.lengths;
        emitterCurves_ = tail.subspan(particleCurveBytes, emitterCurveBytes);
        initialEmitterCount_ = emitterIndex.initialCount;
        return true;
    }

    std::span<const uint8_t> EmitterParameters() const { return emitter_; }
    std::span<const uint8_t> ParticleParameters() const { return particle_; }
    unsigned ParticleCurveCount() const { return unsigned(lengths_.size() / 4); }
    unsigned InitialParticleCurveCount() const { return initialCount_; }
    unsigned EmitterCurveCount() const { return unsigned(emitterLengths_.size() / 4); }
    unsigned InitialEmitterCurveCount() const { return initialEmitterCount_; }
    uint32_t FormFlags() const { return emitter_.empty() ? 0 : Read32(emitter_.data() + 4); }
    float FormParameter(unsigned i) const
    {
        return emitter_.empty() || i >= 6 ? 0.f : std::bit_cast<float>(Read32(emitter_.data() + 28 + i * 4));
    }
    uint16_t AuthoredSeed() const { return emitter_.empty() ? 0 : Read16(emitter_.data() + 138); }
    unsigned Duration() const { return emitter_.empty() ? 0 : Read16(emitter_.data() + 8); }
    unsigned StartDelay() const { return emitter_.empty() ? 0 : Read16(emitter_.data() + 20); }
    float BaseEmissionCount() const
    {
        return emitter_.empty() ? 0.f : std::bit_cast<float>(Read32(emitter_.data() + 16));
    }

    unsigned ParticleLife(uint32_t& seed) const
    {
        if (emitter_.empty()) return 0;
        const unsigned base = Read16(emitter_.data() + 10);
        const auto spread = std::bit_cast<int8_t>(emitter_[12]);
        if (!spread) return base;

        // EmitterForm::CalcLife (80037B00). The emitter's RNG is also
        // consumed by the form and movement routines between lifetime draws.
        const float random = NextRandom(seed);
        const float randomness = float(spread) / 100.f;
        const float scaled = float(base) * random;
        const float reduction = randomness * scaled;
        const float remaining = float(base) - reduction;
        if (remaining < 1.f) return 1;
        if (remaining > 65535.f) return 65535;
        return unsigned(int(base) - int(reduction));
    }

    std::span<const uint8_t> ParticleCurve(unsigned index) const
    {
        return CurveAt(lengths_, curves_, index);
    }

    std::span<const uint8_t> EmitterCurve(unsigned index) const
    {
        return CurveAt(emitterLengths_, emitterCurves_, index);
    }

private:
    struct CurveIndex {
        std::span<const uint8_t> lengths{};
        unsigned initialCount = 0;
        bool valid = false;
    };

    static uint32_t Read32(const uint8_t* word)
    {
        return uint32_t(word[0]) << 24 | uint32_t(word[1]) << 16 | uint32_t(word[2]) << 8 | word[3];
    }

    static unsigned Read16(const uint8_t* word)
    {
        return unsigned(word[0]) << 8 | word[1];
    }

    static CurveIndex ReadCurveIndex(std::span<const uint8_t>& remaining)
    {
        if (remaining.size() < 4) return {};
        const unsigned count = unsigned(remaining[0]) * 256 + remaining[1];
        const unsigned initial = unsigned(remaining[2]) * 256 + remaining[3];
        if (initial > count || count > (remaining.size() - 4) / 8) return {};
        const auto lengths = remaining.subspan(4 + count * 4, count * 4);
        remaining = remaining.subspan(4 + count * 8);
        return {lengths, initial, true};
    }

    static bool CurveBytes(std::span<const uint8_t> lengths, size_t available, size_t& used)
    {
        for (size_t offset = 0; offset < lengths.size(); offset += 4) {
            const auto size = Read32(lengths.data() + offset);
            if (size < 32 || size > available - used) return false;
            used += size;
        }
        return true;
    }

    static std::span<const uint8_t> CurveAt(std::span<const uint8_t> lengths,
            std::span<const uint8_t> curves, unsigned index)
    {
        if (index >= lengths.size() / 4) return {};
        size_t start = 0;
        for (unsigned i = 0; i < index; ++i) start += Read32(lengths.data() + 4 * i);
        return curves.subspan(start, Read32(lengths.data() + 4 * index));
    }

    std::span<const uint8_t> emitter_, particle_, lengths_, curves_;
    std::span<const uint8_t> emitterLengths_, emitterCurves_;
    unsigned initialCount_ = 0, initialEmitterCount_ = 0;
};

class EmitterBank {
public:
    static constexpr unsigned SineTableBytes = 256 * 4 * sizeof(float);

    bool Bind(std::span<const uint8_t> bank)
    {
        records_ = {};
        sineTable_ = {};
        constexpr size_t directoryBytes = 8 + RecordCount * 8;
        if (bank.size() < directoryBytes + SineTableBytes || std::memcmp(bank.data(), "WCPICK02", 8) != 0)
            return false;

        const auto emitterBytes = bank.size() - SineTableBytes;
        std::array<std::span<const uint8_t>, RecordCount> records;
        size_t nextOffset = directoryBytes;
        for (unsigned index = 0; index < records.size(); ++index) {
            const auto* entry = bank.data() + 8 + index * 8;
            const auto offset = ReadOffset(entry);
            const auto size = ReadOffset(entry + 4);
            if (offset != nextOffset || size < 8 || size > emitterBytes - nextOffset)
                return false;
            records[index] = bank.subspan(nextOffset, size);
            nextOffset += size;
        }
        if (nextOffset != emitterBytes) return false;
        records_ = records;
        sineTable_ = bank.last(SineTableBytes);
        return true;
    }

    std::span<const uint8_t> Record(EmitterKind kind, bool splitScreen = false) const
    {
        return records_[static_cast<unsigned>(kind) + (splitScreen ? 3 : 0)];
    }

    std::span<const uint8_t> SineTable() const { return sineTable_; }

private:
    static constexpr unsigned RecordCount = 6;

    static uint32_t ReadOffset(const uint8_t* word)
    {
        return uint32_t(word[0]) | uint32_t(word[1]) << 8 | uint32_t(word[2]) << 16 | uint32_t(word[3]) << 24;
    }

    std::array<std::span<const uint8_t>, RecordCount> records_{};
    std::span<const uint8_t> sineTable_;
};

}
