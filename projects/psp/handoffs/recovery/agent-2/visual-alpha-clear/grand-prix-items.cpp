#include "grand-prix-items.h"
#include "race-log.h"

#include <game/field/ObjectFlowTable.hh>
#include <game/item/ItemDirector.hh>
#include <game/item/KartItem.hh>
#include <game/kart/CollisionGroup.hh>
#include <game/kart/KartAction.hh>
#include <game/kart/KartMove.hh>
#include <game/kart/KartObject.hh>
#include <game/kart/KartObjectManager.hh>
#include <game/system/CourseMap.hh>
#include <game/system/RaceConfig.hh>
#include <game/system/RaceManager.hh>
#include <game/system/ResourceManager.hh>
#include <game/system/map/MapdataGeoObj.hh>

#include <algorithm>
#include <cstdio>

namespace {
namespace Field = Kinoko::Field;
namespace System = Kinoko::System;
using Kinoko::EGG::Vector3f;
constexpr float WiiToPsp = .01f;
constexpr float DegreesToRadians = .0174532925199433f;
// PAL Item::PlayerRoulette::DecideItem and Update for the ordinary GP roll.
constexpr unsigned RouletteFrames = 184;
constexpr unsigned EarliestRouletteStop = 60;
constexpr float RouletteStartSpeed = 1.1f;
constexpr float RouletteDecay = 0.9675f;
constexpr float RouletteSpeedFloor = 0.002f;
// Normal Luigi Circuit boxes use PAL ObjItembox's 150-tick inactive setting.
// Update compares the old age to that setting before starting the growth phase.
constexpr unsigned BoxRespawnFrames = 150 + 1;
constexpr unsigned BoxCollisionGrowthTick = 10;
constexpr unsigned BoxGrowthPeakTick = 12;
constexpr float BoxGrowthPeakScale = 1.2f;
// preview.cpp adds this hover height multiplied by the supplied model scale.
constexpr float NativeBoxHoverHeight = 1.6f;
constexpr unsigned BananaItem = 2;
constexpr unsigned Mushroom = 0x04;
constexpr unsigned TripleMushroom = 0x05;
constexpr unsigned Lightning = 0x08;
constexpr unsigned GoldenMushroom = 0x0a;
constexpr unsigned PowBlock = 0x0d;
constexpr unsigned LightningLockTicks = 1800;
// Kart::Movement::ApplyShock adds 72 to the halfword table at 80891A20.
constexpr std::array<unsigned, 12> LightningShrinkTicks{
    690, 645, 600, 555, 510, 450, 390, 330, 270, 210, 150, 90,
};
// PAL Golden Mushroom activation sets a 450-tick inventory timer on first use
// and records a reuse threshold 12 ticks below the current timer.
constexpr unsigned GoldenDuration = 450;
constexpr unsigned GoldenReuseTicks = 12;

struct AwardUnits {
    uint8_t object, count;
};
// Normal PAL GP. 807BCAE0 maps award IDs to object IDs and units.
// 80790AFC and 80795CCC install the normal holder limits in object order.
constexpr std::array<uint8_t, 15> ObjectLimits{12, 8, 16, 12, 3, 1, 1, 6, 2, 3, 1, 1, 2, 1, 1};
constexpr std::array<AwardUnits, 19> AwardObjects{{
    {0, 1}, {1, 1}, {2, 1}, {7, 1}, {3, 1}, {3, 3}, {9, 1},
    {5, 1}, {6, 1}, {4, 1}, {12, 1}, {8, 1}, {10, 1}, {11, 1},
    {14, 1}, {13, 1}, {0, 3}, {1, 3}, {2, 3},
}};

constexpr bool HasNativeCharges(unsigned item)
{
    return item == Mushroom || item == TripleMushroom;
}

// PAL SlotData reloads these timers at race frame 240, after box pickups,
// then decrements each one. The native race counts that game tick as frame 1.
struct OpeningItemTimer {
    unsigned item;
    unsigned ticks;
};
constexpr OpeningItemTimer OpeningItemTimers[]{
    {0x07, 1800}, // Blue Shell
    {Lightning, LightningLockTicks},
    {0x0c, 900},  // Blooper
    {PowBlock, PowSequence::AwardLockTicks},
};
constexpr bool OpeningTimerActive(unsigned frame, unsigned ticks)
{
    return frame > 1 && frame <= ticks;
}
static_assert(!OpeningTimerActive(1, 900) && OpeningTimerActive(2, 900));
static_assert(OpeningTimerActive(900, 900) && !OpeningTimerActive(901, 900));
static_assert(OpeningTimerActive(1200, 1200) && !OpeningTimerActive(1201, 1200));
static_assert(OpeningTimerActive(1800, 1800) && !OpeningTimerActive(1801, 1800));


bool HitsBox(Kinoko::Kart::CollisionGroup& group, const ScePspFVector3& position, float radius)
{
    const Vector3f center(position.x, position.y, position.z);
    for (unsigned i = 0; i < group.hitboxCount(); ++i) {
        const auto& hitbox = group.hitbox(i);
        const auto& start = hitbox.lastPos();
        const auto& end = hitbox.worldPos();
        const float reach = hitbox.radius() + radius;
        // The expanded segment bounds must contain the box center before a sphere can hit it.
        if (center.x < std::min(start.x, end.x) - reach ||
            center.x > std::max(start.x, end.x) + reach ||
            center.z < std::min(start.z, end.z) - reach ||
            center.z > std::max(start.z, end.z) + reach)
            continue;

        const auto delta = end - start;
        const auto fromCenter = start - center;
        const float lengthSq = delta.dot(delta);
        const float t = lengthSq > 0 ? std::clamp(-fromCenter.dot(delta) / lengthSq, 0.0f, 1.0f) : 0;
        const auto nearest = fromCenter + delta * t;
        if (nearest.dot(nearest) <= reach * reach) return true;
    }
    return false;
}
}

bool GrandPrixItems::Load()
{
    if (auto* fixture = std::fopen("qa-first-banana", "rb")) {
        std::fclose(fixture);
        qaBanana_ = true;
    }
    Banana::SineTable table{};
    if (auto* sine = std::fopen("item-sine.bin", "rb")) {
        for (auto& row : table) {
            for (auto* component : {&row.sine,&row.cosine,&row.sineDelta,&row.cosineDelta}) {
                uint8_t bytes[4]{};
                if (std::fread(bytes,1,4,sine)!=4) { std::fclose(sine); return false; }
                *component=std::bit_cast<float>((uint32_t(bytes[0])<<24)|(uint32_t(bytes[1])<<16)|
                                                (uint32_t(bytes[2])<<8)|uint32_t(bytes[3]));
            }
        }
        std::fclose(sine);
        bananas_.LoadSine(table);
    } else {
        return false;
    }
    const Field::ObjectFlowTable objects("ObjFlow.bin");
    const auto* itemBox = objects.set(objects.slot(Field::ObjectId::Itembox));
    if (!itemBox || Kinoko::parse<int16_t>(itemBox->mode) != static_cast<int>(Field::CollisionMode::Sphere))
        return false;
    const float boxRadius = Kinoko::parse<int16_t>(itemBox->params.sphere.radius);
    if (!(boxRadius > 0)) return false;

    const auto* map = System::CourseMap::Instance();
    for (unsigned i = 0; i < map->getGeoObjCount(); ++i) {
        const auto* object = map->getGeoObj(i);
        if (object->id() != static_cast<unsigned>(Field::ObjectId::Itembox) ||
            !(object->presenceFlag() & 1)) continue;
        if (boxCount_ == boxes_.size()) return false;
        const auto& src = object->pos();
        const auto& scale = object->scale();
        boxes_[boxCount_] = {{src.x * WiiToPsp, src.y * WiiToPsp, src.z * WiiToPsp},
                            {scale.x, scale.y, scale.z}, object->rot().y * DegreesToRadians, 0};
        boxCollisions_[boxCount_++] = {{src.x, src.y, src.z}, {scale.x, scale.y, scale.z},
                                      boxRadius * std::max({scale.x, scale.y, scale.z})};
    }

    size_t bytes = 0;
    const auto* data = static_cast<const uint8_t*>(
        System::ResourceManager::Instance()->getFile("ItemSlot.bin", &bytes, System::ArchiveId::Core));
    // The native race currently configures either one player or one player and one rival.
    hasRival_ = System::RaceConfig::Instance()->raceScenario().playerCount == 2;
    constexpr unsigned TableBytes = 2 + PositionCount * ItemCount;
    const unsigned tableCount = hasRival_ ? 2 : 1;
    if (!data || bytes < 1 + tableCount * TableBytes || data[0] < tableCount) return false;
    // Normal GP uses the human matrix first and the CPU matrix second.
    for (unsigned i = 0; i < tableCount; ++i) {
        const auto* matrix = data + 1 + i * TableBytes;
        if (matrix[0] != PositionCount || matrix[1] != ItemCount) return false;
        auto& table = tables_[i];
        for (unsigned position = 0; position < PositionCount; ++position) {
            unsigned total = 0;
            for (unsigned item = 0; item < ItemCount; ++item) {
                const auto weight = matrix[2 + item * PositionCount + position];
                table.weights[position][item] = weight;
                total += weight;
            }
            table.totals[position] = total;
        }
    }
#if MKW_PSP_RACE_BENCH
    if (auto* file = std::fopen("qa-gp-item-rank", "rb")) {
        const int rank = std::fgetc(file);
        const bool valid = rank >= 1 && rank <= int(PositionCount) && std::fgetc(file) == EOF;
        std::fclose(file);
        if (!valid) return false;
        qaPosition_ = unsigned(rank);
    }
    if (auto* file = std::fopen("qa-gp-item-trace", "rb")) {
        std::fclose(file);
        qaItemTrace_ = true;
    }
#endif
    Log("item-boxes-loaded", boxCount_, 0);
    return true;
}

void GrandPrixItems::AdvanceBoxes()
{
    for (unsigned i = 0; i < boxCount_; ++i) {
        auto& box = boxes_[i];
        auto& bounds = boxCollisions_[i];
        if (bounds.growthTick == BoxGrowthTicks) continue;

        float factor = 0;
        if (box.respawn) {
            if (--box.respawn) continue;
        } else {
            // PAL ObjItembox::Update (80828860), normalized to the cooked mesh's rest scale.
            const unsigned age = ++bounds.growthTick;
            if (age <= BoxGrowthPeakTick) {
                const float remaining = float(BoxGrowthPeakTick - age);
                constexpr float span = BoxGrowthPeakTick - 1;
                factor = BoxGrowthPeakScale + (-BoxGrowthPeakScale * remaining * remaining) / (span * span);
            } else {
                const float elapsed = float(age - BoxGrowthPeakTick);
                constexpr float span = BoxGrowthTicks - BoxGrowthPeakTick;
                factor = BoxGrowthPeakScale - ((BoxGrowthPeakScale - 1) * elapsed * elapsed) / (span * span);
            }
        }
        box.scale = {bounds.baseScale.x * factor, bounds.baseScale.y * factor,
                     bounds.baseScale.z * factor};
        // The source grows around a fixed center. Cancel the renderer's scale-dependent hover shift.
        const float baseExtent = std::max({bounds.baseScale.x, bounds.baseScale.y, bounds.baseScale.z});
        box.position.y = bounds.center.y * WiiToPsp + NativeBoxHoverHeight * baseExtent * (1 - factor);
    }
}

void GrandPrixItems::Step(Kinoko::Kart::KartObject& kart, unsigned raceMs, unsigned position)
{
    ++frame_;
    AdvanceBoxes();
    bananas_.StepActors(raceMs);
    bananas_.StepOwner(kart,0,raceMs);
    auto* rival = hasRival_ && !System::RaceManager::Instance()->player(1).raceTimer().valid
        ? Kinoko::Kart::KartObjectManager::Instance()->object(1) : nullptr;
#if MKW_PSP_RACE_BENCH
    const unsigned playerPosition = qaPosition_ ? qaPosition_ : position;
#else
    const unsigned playerPosition = position;
#endif
    // The Wii race processes box collisions for the field before updating roulettes.
    CollectBoxes(kart, player_, raceMs, playerPosition, 0);
    if (rival) CollectBoxes(*rival, rival_, raceMs, position == 1 ? 2 : 1, 1);
    UpdatePow(kart, rival, raceMs);
    UpdateSlot(kart, player_, raceMs, 0, position);
    if (rival) bananas_.StepOwner(*rival,1,raceMs);
    if (rival) UpdateSlot(*rival, rival_, raceMs, 1, position == 1 ? 2 : 1);
}

void GrandPrixItems::CollectBoxes(Kinoko::Kart::KartObject& kart, Slot& slot,
                                 unsigned raceMs, unsigned position, unsigned index)
{
    const auto& status = kart.status();
    if (status.onBit(Kinoko::Kart::eStatus::InRespawn)) {
        // PAL KartMove::calcRespawnStart clears this racer's held item and roulette.
        if (slot.held != Empty || slot.rolling) {
            Log(index ? "item-rival-respawn-clear" : "item-respawn-clear",
                slot.rolling ? slot.award : slot.held, raceMs);
            Kinoko::Item::ItemDirector::Instance()->kartItem(index).inventory().clear();
            slot = {};
        }
        return;
    }
    if (status.onBit(Kinoko::Kart::eStatus::BeforeRespawn)) return;

    auto& collision = *kart.collisionGroup();
    unsigned effectBox = boxCount_;
    for (unsigned i = 0; i < boxCount_; ++i) {
        auto& box = boxes_[i];
        auto& bounds = boxCollisions_[i];
        if (box.respawn || bounds.growthTick < BoxCollisionGrowthTick ||
            !HitsBox(collision, bounds.center, bounds.radius)) continue;

        // PAL ObjItembox hides and restarts its timer even when the slot rejects an award.
        box.respawn = BoxRespawnFrames;
        bounds.growthTick = 0;
        effectBox = i;
        if (slot.held != Empty || slot.rolling) {
#if MKW_PSP_RACE_BENCH
            if (qaItemTrace_)
                Log(index ? "item-rival-box-contact" : "item-box-contact", i, raceMs);
#endif
            continue;
        }
        slot.award = RollAward(std::clamp(position, 1u, PositionCount), index);
        Log(index ? "item-rival-box-pickup" : "item-box-pickup", i, raceMs);
        slot.phase = 0;
        slot.speed = RouletteStartSpeed;
        slot.rolling = true;
        slot.revealing = false;
        slot.age = 0;
        slot.preview = RollPreview(Empty, index);
#if MKW_PSP_RACE_BENCH
        if (!index) Log("item-preview", slot.preview, raceMs);
#endif
    }
    if (effectBox < boxCount_) {
        // Wii collision overwrites one pending effect position per racer. The last
        // contact supplies the object translation for the effect update.
        const auto& center = boxCollisions_[effectBox].center;
        boxBreaks_[effectBox] = {{center.x * WiiToPsp, center.y * WiiToPsp, center.z * WiiToPsp},
                                 frame_, index};
#if MKW_PSP_RACE_BENCH
        if (qaItemTrace_)
            RaceLog("item-box-break box=%u tick=%u racer=%u\n", effectBox, frame_, index);
#endif
    }
}

void GrandPrixItems::UpdatePow(Kinoko::Kart::KartObject& kart, Kinoko::Kart::KartObject* rival,
                               unsigned raceMs)
{
    const std::array<Kinoko::Kart::KartObject*, 2> racers{&kart, rival};
    const auto cues = pow_.Advance();
    for (unsigned index = 0; index < racers.size(); ++index) {
        auto* racer = racers[index];
        if (!racer) continue;
        if (racer->action()->takePowHit()) {
            (index == 0 ? player_ : rival_) = {};
            Log("item-pow-hit", index, raceMs);
        }
        if (cues.shockwave == 3 && pow_.Targets(index)) {
            racer->action()->armPowDamage();
        }
    }
#if MKW_PSP_RACE_BENCH
    if (cues.modelPulse) Log("item-pow-pulse", cues.modelPulse, raceMs);
    if (cues.shockwave) Log("item-pow-wave", cues.shockwave, raceMs);
#endif
}

void GrandPrixItems::UseLightning(unsigned racer, unsigned place, unsigned raceMs)
{
    // ObjThunder::ApplyToPlayers addresses every opponent by stable racer
    // index. This runner currently has at most one opponent.
    if (hasRival_) {
        const auto opponent = 1 - racer;
        auto* kart = Kinoko::Kart::KartObjectManager::Instance()->object(opponent);
        using Kinoko::Kart::eStatus;
        // The named native equivalents of the interaction and movement gates
        // in 80798728 and 80580778. Other Wii item states are not modeled here.
        if (kart->status().offBit(eStatus::TriggerRespawn, eStatus::InCannon, eStatus::CannonStart,
                                  eStatus::InRespawn, eStatus::AfterRespawn)) {
            const unsigned targetPlace = place == 1 ? 2 : 1;
            const unsigned duration = 72 + LightningShrinkTicks[LightningShrinkTicks.size() - 3 + targetPlace];
            kart->move()->applyShrink(duration);
            (opponent == 0 ? player_ : rival_) = {};
            Log("item-lightning-hit", opponent, raceMs);
        }
    }
    lightningLockUntil_ = frame_ + LightningLockTicks;
    Log("item-lightning-use", racer, raceMs);
}

void GrandPrixItems::UpdateSlot(Kinoko::Kart::KartObject& kart, Slot& slot,
                                unsigned raceMs, unsigned index, unsigned place)
{
    auto& kartItem = Kinoko::Item::ItemDirector::Instance()->kartItem(index);
    auto& inventory = kartItem.inventory();
    const bool respawning = kart.status().onBit(Kinoko::Kart::eStatus::BeforeRespawn,
                                                Kinoko::Kart::eStatus::InRespawn);
    const bool accepted = kartItem.itemPressAccepted() && !respawning;
    if (accepted && slot.held == BananaItem && bananas_.Attach(kart,index,raceMs)) {
        slot = {};
    }
    const bool lightningUsed = accepted && slot.held == Lightning;
    if (lightningUsed) {
        UseLightning(index, place, raceMs);
        slot = {};
    }
    const bool powUsed = accepted && slot.held == PowBlock;
    if (powUsed) {
        const unsigned otherPlace = place == 1 ? 2 : 1;
        const std::array<unsigned, 2> places{index == 0 ? place : otherPlace,
                                             index == 1 ? place : otherPlace};
        pow_.Use(index, std::span(places).first(hasRival_ ? 2 : 1), frame_);
        Log("item-pow-use", index, raceMs);
        slot = {};
    }
#if MKW_PSP_RACE_BENCH
    const unsigned beforeGolden = slot.goldenTicks;
    bool goldenUsed = false;
#endif
    if (slot.held == GoldenMushroom) {
        const bool expired = slot.goldenTicks && --slot.goldenTicks == 0;
        if (expired) {
            if (!index) Log("item-golden-expired", slot.held, raceMs);
            slot.held = Empty;
            slot.goldenTicks = slot.goldenReadyAt = 0;
        } else if (accepted && frame_ >= slot.goldenReadyAt) {
            if (!slot.goldenTicks) slot.goldenTicks = GoldenDuration;
            slot.goldenReadyAt = frame_ + GoldenReuseTicks;
            kartItem.activateMushroom();
#if MKW_PSP_RACE_BENCH
            goldenUsed = true;
#endif
        }
    }
#if MKW_PSP_RACE_BENCH
    if (!index && qaItemTrace_) {
        const unsigned charges = unsigned(inventory.currentCount());
        const bool boosting = kart.status().onBit(Kinoko::Kart::eStatus::MushroomBoost);
        if (accepted || charges != qaCharges_ || boosting != qaWasBoosting_ ||
            (beforeGolden && !slot.goldenTicks)) {
            const bool used = lightningUsed || powUsed || goldenUsed || (accepted && charges < qaCharges_);
            RaceLog("item-state frame=%u race_ms=%u held=%u accepted=%u use=%u charges=%u->%u "
                    "boost=%u->%u golden=%u->%u speed=%.3f\n", frame_, raceMs, slot.held,
                    unsigned(accepted), unsigned(used), qaCharges_, charges,
                    unsigned(qaWasBoosting_), unsigned(boosting), beforeGolden, slot.goldenTicks,
                    double(kart.speed() * 60 * WiiToPsp));
        }
        qaCharges_ = charges;
        qaWasBoosting_ = boosting;
    }
#endif
    if (HasNativeCharges(slot.held) && inventory.id() == Kinoko::Item::ItemId::None) {
        // RaceScene has already processed native Mushroom use and item loss this tick.
        Log(index ? "item-rival-mushroom-slot-cleared" : "item-mushroom-slot-cleared", slot.held, raceMs);
        slot.held = Empty;
    }

    if (!slot.rolling) return;

    ++slot.age;
    slot.speed = slot.speed * RouletteDecay + RouletteSpeedFloor;
    slot.phase += slot.speed;
    const bool iconBoundary = slot.phase >= 1.f;
    if (!slot.revealing) {
        if (iconBoundary) {
            slot.phase -= 1.f;
            slot.preview = RollPreview(slot.preview, index);
#if MKW_PSP_RACE_BENCH
            if (!index) Log("item-preview", slot.preview, raceMs);
#endif
        }
        // PAL PlayerRoulette checks the accepted press after advancing the preview.
        slot.revealing = slot.age > RouletteFrames;
        const bool stopped = !slot.revealing && slot.age >= EarliestRouletteStop && accepted;
        slot.revealing |= stopped;
#if MKW_PSP_RACE_BENCH
        if (!index && stopped) Log("item-roulette-stop", slot.age, raceMs);
#endif
    } else if (iconBoundary) {
        if (slot.preview == slot.award) {
            slot.held = slot.award;
            slot.rolling = false;
            if (HasNativeCharges(slot.held)) {
                inventory.setItem(static_cast<Kinoko::Item::ItemId>(slot.held));
                if (slot.held == Mushroom) inventory.useItem(2);
#if MKW_PSP_RACE_BENCH
                if (!index) qaCharges_ = unsigned(inventory.currentCount());
#endif
            }
            Log(index ? "item-rival-award" : "item-award", slot.held, raceMs);
        } else {
            slot.phase -= 1.f;
            slot.preview = slot.award;
#if MKW_PSP_RACE_BENCH
            if (!index) Log("item-reveal", slot.preview, raceMs);
#endif
        }
    }
}

unsigned GrandPrixItems::RollAward(unsigned position, unsigned tableIndex) const
{
    const auto& table = tables_[tableIndex];
    auto weights = table.weights[position - 1];
    auto total = table.totals[position - 1];
    for (const auto& timer : OpeningItemTimers) {
        if (OpeningTimerActive(frame_, timer.ticks) ||
            (timer.item == Lightning && frame_ <= lightningLockUntil_) ||
            (timer.item == PowBlock && pow_.AwardLocked(frame_))) {
            total -= weights[timer.item];
            weights[timer.item] = 0;
        }
    }

    // Player::GetHeldCount includes the award reserved by a normal in-progress roulette.
    std::array<unsigned, ObjectLimits.size()> heldUnits{};
    const auto countSlot = [&](const Slot& slot, unsigned racer) {
        const unsigned item = slot.rolling ? slot.award : slot.held;
        if (item >= AwardObjects.size()) return;
        const auto award = AwardObjects[item];
        const unsigned count = !slot.rolling && HasNativeCharges(item)
            ? Kinoko::Item::ItemDirector::Instance()->kartItem(racer).inventory().currentCount()
            : award.count;
        heldUnits[award.object] += count;
    };
    heldUnits[BananaItem] += bananas_.ActiveCount();
    countSlot(player_, 0);
    if (hasRival_) countSlot(rival_, 1);
    for (unsigned item = 0; item < weights.size(); ++item) {
        const unsigned object = AwardObjects[item].object;
        // One remaining unit admits the award, even when it grants three units.
        if (heldUnits[object] < ObjectLimits[object]) continue;
        total -= weights[item];
        weights[item] = 0;
    }
    auto& rng = System::RaceManager::Instance()->random();
    auto value = rng.getU32(total);
    if (!tableIndex && qaBanana_) return BananaItem;
#if MKW_PSP_RACE_BENCH
    RaceLog("item-rng award position=%u value=%u state=%016llx total=%u racer=%u\n",
            position, unsigned(value), static_cast<unsigned long long>(rng.state()), total, tableIndex);
#endif
    for (unsigned id = 0; id < weights.size(); ++id) {
        if (value < weights[id]) return id;
        value -= weights[id];
    }
    // PAL still advances the RNG on a zero-total draw before using the Mushroom fallback.
    return Mushroom;
}

unsigned GrandPrixItems::RollPreview(unsigned previous, [[maybe_unused]] unsigned racer) const
{
    auto& rng = System::RaceManager::Instance()->random();
    const unsigned index = rng.getU32(ItemCount);
    const unsigned next = index == previous ? (index + 1) % ItemCount : index;
#if MKW_PSP_RACE_BENCH
    RaceLog("item-rng preview previous=%u next=%u state=%016llx racer=%u\n", previous, next,
            static_cast<unsigned long long>(rng.state()), racer);
#endif
    return next;
}

unsigned GrandPrixItems::HudItem(unsigned mushrooms) const
{
    if (player_.rolling) return player_.preview;
    if (player_.held == TripleMushroom) {
        if (mushrooms == 2) return DoubleMushroomIcon;
        if (mushrooms == 1) return Mushroom;
    }
    return player_.held;
}

float GrandPrixItems::Spin() const
{
    return float(frame_ % 180) * (2 * DegreesToRadians);
}

void GrandPrixItems::Log(const char* event, unsigned id, unsigned raceMs)
{
    RaceLog("%s id=%u race_ms=%u\n", event, id, raceMs);
}
