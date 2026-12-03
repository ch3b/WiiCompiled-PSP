#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <span>

struct CpuTuningSource {
    static constexpr unsigned SpeedRows = 416;
    static constexpr unsigned SpeedComponents = 3;
    static constexpr unsigned ActionSets = 3;
    static constexpr unsigned ActionValues = 12 * 8;
    static constexpr unsigned CourseCount = 32;
    static constexpr unsigned FloatBytes = 4;
    static constexpr unsigned SpeedBytes = SpeedRows * SpeedComponents * FloatBytes;
    static constexpr unsigned ActionBytes = ActionSets * ActionValues * FloatBytes;
    using Speed = std::array<float, SpeedComponents>;
    using Actions = std::array<std::uint8_t, ActionValues>;

    static float ReadFloat(std::span<const std::uint8_t> bytes, unsigned index)
    {
        const auto* word = bytes.data() + FloatBytes * index;
        const std::uint32_t bits = (std::uint32_t(word[0]) << 24) | (std::uint32_t(word[1]) << 16) |
                                   (std::uint32_t(word[2]) << 8) | word[3];
        return std::bit_cast<float>(bits);
    }

    // Source 8073AEA8/8073AEBC. Series 0 has four engine classes per course.
    // Series 1..3 each have three class entries per course after series 0.
    static unsigned SpeedIndex(unsigned series, unsigned course, unsigned engine)
    {
        if (series == 0) return course * 4 + engine;
        return CourseCount * 4 + (course + (series - 1) * CourseCount) * 3 + engine;
    }

    static bool ReadSpeed(std::span<const std::uint8_t> bytes, unsigned series, unsigned course,
                          unsigned engine, Speed& result)
    {
        if (bytes.size() != SpeedBytes || series > 3 || course >= CourseCount ||
            engine >= (series == 0 ? 4u : 3u)) return false;
        const unsigned first = SpeedIndex(series, course, engine) * SpeedComponents;
        for (unsigned i = 0; i < result.size(); ++i) result[i] = ReadFloat(bytes, first + i);
        return true;
    }

    // 8073B020 converts each authored float with fctiwz and stores its low byte.
    static bool ReadActions(std::span<const std::uint8_t> bytes, unsigned actionSet, Actions& result)
    {
        if (bytes.size() != ActionBytes || actionSet >= ActionSets) return false;
        const unsigned first = actionSet * ActionValues;
        for (unsigned i = 0; i < result.size(); ++i) {
            result[i] = static_cast<std::uint8_t>(static_cast<std::int32_t>(ReadFloat(bytes, first + i)));
        }
        return true;
    }
    // 8073EFA8 uses the race player's one-based live position.
    static std::uint8_t DriftApproachThreshold(const Actions& actions, unsigned racePosition)
    {
        constexpr unsigned ValuesPerPlace = 8;
        constexpr unsigned DriftApproachColumn = 2;
        if (racePosition == 0 || racePosition > ActionValues / ValuesPerPlace) return 0;
        return actions[(racePosition - 1) * ValuesPerPlace + DriftApproachColumn];
    }
};
