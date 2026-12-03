#pragma once

#include "pow-sequence.h"
#include "race-order.h"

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
    void Step(unsigned raceMs, const RaceOrder& order);
    std::span<const GrandPrixItemBox> Boxes() const { return {boxes_.data(), boxCount_}; }
    unsigned HudItem(unsigned mushrooms) const;
    float Spin() const;
#if MKW_PSP_RACE_BENCH
    unsigned RouletteAge() const { return slots_[0].rolling ? slots_[0].age : 0; }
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
    void UpdateSlot(Kinoko::Kart::KartObject& kart, Slot& slot, unsigned raceMs, unsigned index);
    void UpdatePow(unsigned raceMs);
    void UseLightning(unsigned racer, unsigned raceMs);
    unsigned RollAward(unsigned position, unsigned racer) const;
    unsigned RollPreview(unsigned previous, unsigned racer) const;
    static void Log(const char* event, unsigned id, unsigned raceMs);
    std::array<GrandPrixItemBox, MaxBoxes> boxes_{};
    std::array<BoxCollision, MaxBoxes> boxCollisions_{};
    std::array<ItemTable, 2> tables_{};
    std::array<Slot, PositionCount> slots_{};
    std::array<unsigned, PositionCount> places_{};
    PowSequence pow_;
    unsigned boxCount_ = 0, frame_ = 0, lightningLockUntil_ = 0;
    unsigned racerCount_ = 0;
#if MKW_PSP_RACE_BENCH
    unsigned qaPosition_ = 0, qaCharges_ = 0;
    bool qaItemTrace_ = false, qaWasBoosting_ = false;
#endif
};
