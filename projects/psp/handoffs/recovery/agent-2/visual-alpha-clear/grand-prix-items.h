#pragma once

#include "pow-sequence.h"
#include "banana-race.h"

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

struct GrandPrixItemBoxBreak {
    ScePspFVector3 position{};
    unsigned tick = 0;
    unsigned racer = 0;
};

class GrandPrixItems {
public:
    static constexpr unsigned MaxBoxes = 64;
    static constexpr unsigned Empty = 0x14;
    static constexpr unsigned DoubleMushroomIcon = 19;

    bool Load();
    void Step(Kinoko::Kart::KartObject& kart, unsigned raceMs, unsigned position = 1);
    std::span<const GrandPrixItemBox> Boxes() const { return {boxes_.data(), boxCount_}; }
    // Indexed like Boxes(); tick zero means the box has not broken in this race.
    std::span<const GrandPrixItemBoxBreak> BoxBreaks() const { return {boxBreaks_.data(), boxCount_}; }
    unsigned BananaModels(std::span<BananaVisual::Instance> models) const { return bananas_.Models(models); }
    unsigned Tick() const { return frame_; }
    unsigned HudItem(unsigned mushrooms) const;
    float Spin() const;
#if MKW_PSP_RACE_BENCH
    unsigned RouletteAge() const { return player_.rolling ? player_.age : 0; }
#endif

private:
    static constexpr unsigned PositionCount = 12;
    static constexpr unsigned ItemCount = 19;
    static constexpr unsigned BoxGrowthTicks = 18;
    struct Slot {
        float phase = 0, speed = 0;
        unsigned age = 0, preview = Empty, award = Empty, held = Empty;
        unsigned goldenTicks = 0, goldenReadyAt = 0;
        bool rolling = false, revealing = false;
    };
    struct ItemTable {
        std::array<std::array<uint8_t, ItemCount>, PositionCount> weights{};
        std::array<unsigned, PositionCount> totals{};
    };
    struct BoxCollision {
        ScePspFVector3 center{};
        ScePspFVector3 baseScale{};
        float radius = 0;
        unsigned growthTick = BoxGrowthTicks;
    };

    void AdvanceBoxes();
    void CollectBoxes(Kinoko::Kart::KartObject& kart, Slot& slot, unsigned raceMs, unsigned position,
                      unsigned index);
    void UpdateSlot(Kinoko::Kart::KartObject& kart, Slot& slot, unsigned raceMs, unsigned index,
                    unsigned place);
    void UpdatePow(Kinoko::Kart::KartObject& kart, Kinoko::Kart::KartObject* rival, unsigned raceMs);
    void UseLightning(unsigned racer, unsigned place, unsigned raceMs);
    unsigned RollAward(unsigned position, unsigned tableIndex) const;
    unsigned RollPreview(unsigned previous, unsigned racer) const;
    static void Log(const char* event, unsigned id, unsigned raceMs);
    std::array<GrandPrixItemBox, MaxBoxes> boxes_{};
    std::array<GrandPrixItemBoxBreak, MaxBoxes> boxBreaks_{};
    std::array<BoxCollision, MaxBoxes> boxCollisions_{};
    std::array<ItemTable, 2> tables_{};
    Slot player_{}, rival_{};
    PowSequence pow_;
    Banana::RaceActors bananas_;
    bool qaBanana_{};
    unsigned boxCount_ = 0, frame_ = 0, lightningLockUntil_ = 0;
    bool hasRival_ = false;
#if MKW_PSP_RACE_BENCH
    unsigned qaPosition_ = 0, qaCharges_ = 0;
    bool qaItemTrace_ = false, qaWasBoosting_ = false;
#endif
};
