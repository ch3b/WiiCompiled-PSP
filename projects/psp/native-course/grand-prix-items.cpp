#include "grand-prix-items.h"
#include "race-log.h"

#include <game/field/ObjectFlowTable.hh>
#include <game/item/ItemDirector.hh>
#include <game/item/KartItem.hh>
#include <game/kart/CollisionGroup.hh>
#include <game/kart/KartObjectManager.hh>
#include <game/system/CourseMap.hh>
#include <game/system/RaceManager.hh>
#include <game/system/ResourceManager.hh>
#include <game/system/map/MapdataGeoObj.hh>

#include <algorithm>
#include <cmath>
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
constexpr unsigned BoxRespawnFrames = 180;
constexpr unsigned Mushroom = 0x04;
constexpr unsigned TripleMushroom = 0x05;

// PAL SlotData reloads these timers at race frame 240, after box pickups,
// then decrements each one. The native race counts that game tick as frame 1.
struct OpeningItemTimer {
    unsigned item;
    unsigned ticks;
};
constexpr OpeningItemTimer OpeningItemTimers[]{
    {0x07, 1800}, // Blue Shell
    {0x08, 1800}, // Lightning
    {0x0c, 900},  // Blooper
    {0x0d, 1200}, // POW Block
};
constexpr bool OpeningTimerActive(unsigned frame, unsigned ticks)
{
    return frame > 1 && frame <= ticks;
}
static_assert(!OpeningTimerActive(1, 900) && OpeningTimerActive(2, 900));
static_assert(OpeningTimerActive(900, 900) && !OpeningTimerActive(901, 900));
static_assert(OpeningTimerActive(1200, 1200) && !OpeningTimerActive(1201, 1200));
static_assert(OpeningTimerActive(1800, 1800) && !OpeningTimerActive(1801, 1800));


bool HitsBox(Kinoko::Kart::CollisionGroup& group, const GrandPrixItemBox& box, float radius)
{
    const Vector3f center(box.position.x / WiiToPsp, box.position.y / WiiToPsp,
                         box.position.z / WiiToPsp);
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
    const auto* map = System::CourseMap::Instance();
    for (unsigned i = 0; i < map->getGeoObjCount(); ++i) {
        const auto* object = map->getGeoObj(i);
        if (object->id() != static_cast<unsigned>(Field::ObjectId::Itembox) ||
            !(object->presenceFlag() & 1)) continue;
        if (boxCount_ == boxes_.size()) return false;
        const auto& src = object->pos();
        const auto& scale = object->scale();
        boxes_[boxCount_++] = {{src.x * WiiToPsp, src.y * WiiToPsp, src.z * WiiToPsp},
                              {scale.x, scale.y, scale.z}, object->rot().y * DegreesToRadians, 0};
    }
    const Field::ObjectFlowTable objects("ObjFlow.bin");
    const auto* itemBox = objects.set(objects.slot(Field::ObjectId::Itembox));
    if (!itemBox || Kinoko::parse<int16_t>(itemBox->mode) != static_cast<int>(Field::CollisionMode::Sphere))
        return false;
    boxRadius_ = Kinoko::parse<int16_t>(itemBox->params.sphere.radius);
    if (!(boxRadius_ > 0)) return false;

    size_t bytes = 0;
    const auto* data = static_cast<const uint8_t*>(
        System::ResourceManager::Instance()->getFile("ItemSlot.bin", &bytes, System::ArchiveId::Core));
    if (!data || bytes < 3 + PositionCount * ItemCount ||
        data[1] != PositionCount || data[2] != ItemCount) return false;
    // The first matrix is the player's GP table. Rows are stock item IDs
    // and columns are one-indexed race positions.
    for (unsigned position = 0; position < PositionCount; ++position) {
        unsigned total = 0;
        for (unsigned item = 0; item < ItemCount; ++item) {
            const auto weight = data[3 + item * PositionCount + position];
            weights_[position][item] = weight;
            total += weight;
        }
        weightTotals_[position] = total;
    }
#if MKW_PSP_RACE_BENCH
    if (auto* file = std::fopen("qa-gp-item-rank", "rb")) {
        const int rank = std::fgetc(file);
        const bool valid = rank >= 1 && rank <= int(PositionCount) && std::fgetc(file) == EOF;
        std::fclose(file);
        if (!valid) return false;
        qaPosition_ = unsigned(rank);
    }
#endif
    Log("item-boxes-loaded", boxCount_, 0);
    return weightTotals_[0] != 0;
}

void GrandPrixItems::Step(Kinoko::Kart::KartObject& kart, unsigned raceMs, unsigned position)
{
    ++frame_;
    for (auto& box : std::span(boxes_.data(), boxCount_))
        if (box.respawn) --box.respawn;

    auto& kartItem = Kinoko::Item::ItemDirector::Instance()->kartItem(0);
    auto& inventory = kartItem.inventory();
    if ((held_ == Mushroom || held_ == TripleMushroom) &&
        inventory.id() == Kinoko::Item::ItemId::None) {
        // RaceScene has already processed stock use and item loss this tick.
        Log("item-mushroom-slot-cleared", held_, raceMs);
        held_ = Empty;
        return;
    }

    if (!rolling_) {
        if (held_ != Empty || kart.status().onBit(Kinoko::Kart::eStatus::BeforeRespawn,
                                                 Kinoko::Kart::eStatus::InRespawn))
            return;
#if MKW_PSP_RACE_BENCH
        if (qaPosition_) position = qaPosition_;
#endif
        auto& collision = *kart.collisionGroup();
        for (unsigned i = 0; i < boxCount_; ++i) {
            auto& box = boxes_[i];
            if (box.respawn) continue;
            const float radius = boxRadius_ * std::max({box.scale.x, box.scale.y, box.scale.z});
            if (!HitsBox(collision, box, radius)) continue;
            award_ = RollAward(std::clamp(position, 1u, PositionCount));
            if (award_ == Empty) break;
            box.respawn = BoxRespawnFrames;
            Log("item-box-pickup", i, raceMs);
            roulettePhase_ = 0;
            rouletteSpeed_ = RouletteStartSpeed;
            rolling_ = true;
            revealing_ = false;
            rollAge_ = 0;
            preview_ = RollPreview(Empty);
#if MKW_PSP_RACE_BENCH
            Log("item-preview", preview_, raceMs);
#endif
            break;
        }
    }

    if (rolling_) {
        ++rollAge_;
        rouletteSpeed_ = rouletteSpeed_ * RouletteDecay + RouletteSpeedFloor;
        roulettePhase_ += rouletteSpeed_;
        const bool iconBoundary = roulettePhase_ >= 1.f;
        if (!revealing_) {
            if (iconBoundary) {
                roulettePhase_ -= 1.f;
                preview_ = RollPreview(preview_);
#if MKW_PSP_RACE_BENCH
                Log("item-preview", preview_, raceMs);
#endif
            }
            // PAL PlayerRoulette::Update checks the accepted press after any
            // preview advance on this tick. Holding the button supplies no edge.
            revealing_ = rollAge_ > RouletteFrames;
            const bool stopped = !revealing_ && rollAge_ >= EarliestRouletteStop && kartItem.itemPressAccepted();
            revealing_ |= stopped;
#if MKW_PSP_RACE_BENCH
            if (stopped) Log("item-roulette-stop", rollAge_, raceMs);
#endif
        } else if (iconBoundary) {
            if (preview_ == award_) {
                held_ = award_;
                rolling_ = false;
                if (held_ == Mushroom || held_ == TripleMushroom) {
                    // ItemDirector applies the existing use edge and boost.
                    inventory.setItem(static_cast<Kinoko::Item::ItemId>(held_));
                    if (held_ == Mushroom) inventory.useItem(2);
                }
                Log("item-award", held_, raceMs);
            } else {
                roulettePhase_ -= 1.f;
                preview_ = award_;
#if MKW_PSP_RACE_BENCH
                Log("item-reveal", preview_, raceMs);
#endif
            }
        }
        return;
    }
}

unsigned GrandPrixItems::RollAward(unsigned position) const
{
    auto weights = weights_[position - 1];
    auto total = weightTotals_[position - 1];
    for (const auto& timer : OpeningItemTimers) {
        if (OpeningTimerActive(frame_, timer.ticks)) {
            total -= weights[timer.item];
            weights[timer.item] = 0;
        }
    }
    if (!total) return Empty;
    auto& rng = System::RaceManager::Instance()->random();
    auto value = rng.getU32(total);
#if MKW_PSP_RACE_BENCH
    RaceLog("item-rng award position=%u value=%u state=%016llx total=%u\n", position, unsigned(value),
            static_cast<unsigned long long>(rng.state()), total);
#endif
    for (unsigned id = 0; id < weights.size(); ++id) {
        if (value < weights[id]) return id;
        value -= weights[id];
    }
    return Empty;
}

unsigned GrandPrixItems::RollPreview(unsigned previous) const
{
    auto& rng = System::RaceManager::Instance()->random();
    const unsigned index = rng.getU32(ItemCount);
    const unsigned next = index == previous ? (index + 1) % ItemCount : index;
#if MKW_PSP_RACE_BENCH
    RaceLog("item-rng preview previous=%u next=%u state=%016llx\n", previous, next,
            static_cast<unsigned long long>(rng.state()));
#endif
    return next;
}

unsigned GrandPrixItems::HudItem(unsigned mushrooms) const
{
    if (rolling_) return preview_;
    if (held_ == TripleMushroom) {
        if (mushrooms == 2) return DoubleMushroomIcon;
        if (mushrooms == 1) return Mushroom;
    }
    return held_;
}

float GrandPrixItems::Spin() const
{
    return float(frame_ % 180) * (2 * DegreesToRadians);
}

void GrandPrixItems::Log(const char* event, unsigned id, unsigned raceMs)
{
    RaceLog("%s id=%u race_ms=%u\n", event, id, raceMs);
}
