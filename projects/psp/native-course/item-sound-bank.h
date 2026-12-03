#pragma once

#include <bit>
#include <cstdint>
#include <cstring>
#include <span>

namespace ItemSound {

using Bytes = std::span<const uint8_t>;

constexpr unsigned Half(Bytes bytes, unsigned offset)
{
    return unsigned(bytes[offset]) | unsigned(bytes[offset + 1]) << 8;
}

constexpr uint32_t Word(Bytes bytes, unsigned offset)
{
    return Half(bytes, offset) | uint32_t(Half(bytes, offset + 2)) << 16;
}

inline bool Tagged(Bytes bytes, const char* tag, unsigned headerSize)
{
    return bytes.size() >= headerSize && std::memcmp(bytes.data(), tag, 8) == 0;
}

struct Cue {
    Bytes sequence;
    unsigned pc = 0;
    unsigned bank = 0;
    unsigned priority = 64;
};

inline Cue FindCue(Bytes bytes, unsigned sound)
{
    constexpr unsigned Header = 16, Row = 12;
    const bool authoredPriority = Tagged(bytes, "WCITSEQ2", Header);
    if (!authoredPriority && !Tagged(bytes, "WCITSEQ1", Header)) return {};
    const auto cueCount = Word(bytes, 8);
    const auto sequenceCount = Word(bytes, 12);
    const auto capacity = (bytes.size() - Header) / Row;
    if (cueCount > capacity || sequenceCount > capacity - cueCount) return {};
    for (unsigned i = 0; i < cueCount; ++i) {
        const unsigned entry = Header + i * Row;
        if (Half(bytes, entry) != sound) continue;
        const unsigned file = Half(bytes, entry + 2);
        const auto pc = Word(bytes, entry + 8);
        for (unsigned j = 0; j < sequenceCount; ++j) {
            const unsigned sequence = Header + (cueCount + j) * Row;
            if (Half(bytes, sequence) != file) continue;
            const auto start = Word(bytes, sequence + 4);
            const auto size = Word(bytes, sequence + 8);
            if (start > bytes.size() || size > bytes.size() - start || pc >= size) return {};
            const unsigned priority = authoredPriority ? bytes[entry + 6] : 64;
            if (priority > 127) return {};
            return {bytes.subspan(start, size), pc, Half(bytes, entry + 4), priority};
        }
        break;
    }
    return {};
}

struct Instrument {
    unsigned sample = 0;
    Bytes properties;
    float tuning = 0.f;
};

inline Instrument FindInstrument(Bytes bytes, unsigned program, unsigned key)
{
    constexpr unsigned Header = 16, ProgramRow = 4, RegionRow = 24;
    if (!Tagged(bytes, "WCITBNK1", Header)) return {};
    const auto programs = Word(bytes, 8);
    const auto regions = Word(bytes, 12);
    if (program >= programs || programs > (bytes.size() - Header) / ProgramRow) return {};
    const unsigned base = Header + programs * ProgramRow;
    if (regions > (bytes.size() - base) / RegionRow) return {};
    const unsigned at = Header + program * ProgramRow;
    const unsigned first = Half(bytes, at), count = Half(bytes, at + 2);
    if (first > regions || count > regions - first) return {};
    for (unsigned i = first; i < first + count; ++i) {
        const unsigned region = base + i * RegionRow;
        if (key <= bytes[region])
            return {Word(bytes, region + 4), bytes.subspan(region + 8, 12),
                    std::bit_cast<float>(Word(bytes, region + 20))};
    }
    return {};
}

struct Wave {
    Bytes pcm;
    unsigned rate = 0;
    unsigned loopStart = 0xffffffffu;
    void* sampleContext = nullptr;
    int16_t (*readSample)(void*, unsigned, unsigned) = nullptr;
    unsigned sampleIndex = 0, streamedFrames = 0;

    unsigned Frames() const { return readSample ? streamedFrames : unsigned(pcm.size() / 2); }
};
struct WaveSource {
    void* context = nullptr;
    Wave (*find)(void*, unsigned) = nullptr;
};

inline Wave FindWave(Bytes bytes, unsigned sample)
{
    constexpr unsigned Header = 12, Row = 16;
    if (!Tagged(bytes, "WCITEMS1", Header)) return {};
    const auto count = Word(bytes, 8);
    if (sample >= count || count > (bytes.size() - Header) / Row) return {};
    const unsigned entry = Header + sample * Row;
    const auto start = Word(bytes, entry + 8);
    const auto frames = Word(bytes, entry + 12);
    const auto loop = Word(bytes, entry + 4);
    if (start > bytes.size() || frames > (bytes.size() - start) / 2 ||
        (loop != 0xffffffffu && loop >= frames)) return {};
    return {bytes.subspan(start, frames * 2), Word(bytes, entry), loop};
}

}
