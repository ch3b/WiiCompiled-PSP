#pragma once

#include <psptypes.h>

#include <array>
#include <cstdint>
#include <span>

namespace Kinoko::Kart {
class KartObject;
}

struct GrandPrixItemBox {
    ScePspFVector3 position{}, scale{};
    float yaw = 0;
    unsigned respawn = 0;
};

class GrandPrixItems {
public:
    static constexpr unsigned MaxBoxes = 64;
    static constexpr unsigned Empty = 0x14;
    static constexpr unsigned DoubleMushroomIcon = 19;

    bool Load();
    void Step(Kinoko::Kart::KartObject& kart, unsigned raceMs, unsigned position = 1);
    std::span<const GrandPrixItemBox> Boxes() const { return {boxes_.data(), boxCount_}; }
    unsigned HudItem(unsigned mushrooms) const;
    float Spin() const;
#if MKW_PSP_RACE_BENCH
    unsigned RouletteAge() const { return rolling_ ? rollAge_ : 0; }
#endif

private:
    static constexpr unsigned PositionCount = 12;
    static constexpr unsigned ItemCount = 19;
    unsigned RollAward(unsigned position) const;
    unsigned RollPreview(unsigned previous) const;
    static void Log(const char* event, unsigned id, unsigned raceMs);
    std::array<GrandPrixItemBox, MaxBoxes> boxes_{};
    std::array<std::array<uint8_t, ItemCount>, PositionCount> weights_{};
    std::array<unsigned, PositionCount> weightTotals_{};
    float boxRadius_ = 0;
    unsigned boxCount_ = 0, frame_ = 0;
    float roulettePhase_ = 0, rouletteSpeed_ = 0;
    unsigned rollAge_ = 0, preview_ = Empty, award_ = Empty, held_ = Empty;
    bool rolling_ = false, revealing_ = false;
#if MKW_PSP_RACE_BENCH
    unsigned qaPosition_ = 0;
#endif
};
