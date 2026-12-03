#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <span>

enum class CpuDifficulty : unsigned {
    Easy,
    Normal,
    Hard,
};

struct CpuTuningSelection {
    unsigned engineGroup;
    CpuDifficulty difficulty;
    unsigned speedSeries;
    unsigned speedColumn;

    [[nodiscard]] constexpr unsigned ActionSet() const
    {
        return static_cast<unsigned>(difficulty);
    }

    // 8073999C selects the GP difficulty from CC. 8073ACA8 reads the
    // fourth GP speed column when the scenario has the Mirror flag.
    [[nodiscard]] static constexpr CpuTuningSelection GrandPrix(unsigned engine)
    {
        const unsigned group = EngineGroup(engine);
        return {group, static_cast<CpuDifficulty>(group), 0, engine};
    }

    // 8073AE1C–8073AE7C selects a VS series by CC and a column by the
    // requested CPU difficulty. Mirror shares the 150cc VS series.
    [[nodiscard]] static constexpr CpuTuningSelection Versus(unsigned engine, CpuDifficulty difficulty)
    {
        const unsigned group = EngineGroup(engine);
        return {group, difficulty, group + 1, static_cast<unsigned>(difficulty)};
    }

private:
    [[nodiscard]] static constexpr unsigned EngineGroup(unsigned engine)
    {
        return engine < 2 ? engine : 2;
    }
};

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
    // Series 1..3 each have three difficulty columns per course after series 0.
    static unsigned SpeedIndex(unsigned series, unsigned course, unsigned column)
    {
        if (series == 0) return course * 4 + column;
        return CourseCount * 4 + (course + (series - 1) * CourseCount) * 3 + column;
    }

    static bool ReadSpeed(std::span<const std::uint8_t> bytes, unsigned series, unsigned course,
                          unsigned column, Speed& result)
    {
        if (bytes.size() != SpeedBytes || series > 3 || course >= CourseCount ||
            column >= (series == 0 ? 4u : 3u)) return false;
        const unsigned first = SpeedIndex(series, course, column) * SpeedComponents;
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
