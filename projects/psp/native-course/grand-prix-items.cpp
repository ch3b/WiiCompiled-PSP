#include <limits>
#include "grand-prix-items.h"
#include "grand-prix-merit.h"
#include "race-log.h"
#if MKW_PSP_BLOOPER_BATCH
#include "item-pickup-resource.h"
#endif
#if MKW_PSP_BLUE_SHELL_BATCH
#include "item-actors/blue-shell-steering.h"
#endif
#if MKW_PSP_BLOOPER_BATCH || MKW_PSP_BLUE_SHELL_BATCH
#include "item-actors/race-power-items.h"
#endif

#include <game/field/ObjectFlowTable.hh>
#include <game/item/ItemDirector.hh>
#include <game/item/KartItem.hh>
#include <game/kart/CollisionGroup.hh>
#include <game/kart/KartAction.hh>
#if MKW_PSP_POWER_BATCH
#include <game/kart/KartContact.hh>
#endif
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

#if MKW_PSP_SHELL_KART_HULL
namespace KartItem {
bool CheckNativeContact(const ContactActor& actor, Kinoko::Kart::KartObject& kart, uint8_t racerIndex);
}
#endif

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
constexpr unsigned BlueShell = 0x07;
constexpr unsigned Blooper = 0x0c;
constexpr unsigned BlooperLockTicks = 900;
#if MKW_PSP_CLOUD_BATCH
#if MKW_PSP_BULLET_BATCH
constexpr unsigned BulletBill = 0x0f;
#endif
constexpr unsigned ThunderCloud = 0x0e;
constexpr auto CloudStatus = static_cast<Kinoko::Kart::eStatus>(2 * 32 + 29);
#endif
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
    {BlueShell, 1800},
    {Lightning, LightningLockTicks},
    {Blooper, BlooperLockTicks},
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


struct PickupSweepBounds {
    float left = std::numeric_limits<float>::infinity();
    float right = -std::numeric_limits<float>::infinity();
    float near = std::numeric_limits<float>::infinity();
    float far = -std::numeric_limits<float>::infinity();
    float maxRadius = 0.f;

    explicit PickupSweepBounds(Kinoko::Kart::CollisionGroup& group)
    {
        for (unsigned i = 0; i < group.hitboxCount(); ++i) {
            const auto& hitbox = group.hitbox(i);
            const auto& start = hitbox.lastPos();
            const auto& end = hitbox.worldPos();
            left = std::min({left, start.x, end.x});
            right = std::max({right, start.x, end.x});
            near = std::min({near, start.z, end.z});
            far = std::max({far, start.z, end.z});
            maxRadius = std::max(maxRadius, hitbox.radius());
        }
    }
};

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

#if MKW_PSP_ITEM_AUDIO
void GrandPrixItems::OnMushroomBoost(unsigned racer, Banana::Vector position, bool beforeItemStep, bool playDashSound)
{
    if (racer >= racerCount_) return;
#if MKW_PSP_MUSHROOM_FX
    mushroomBoost_[racer].Start(frame_, beforeItemStep);
    if (!beforeItemStep) SpawnBoostChild(racer);
#else
    (void)beforeItemStep;
#endif
    if (playDashSound && sound_) sound_(soundContext_, 412, racer, &position);
}
#endif

#if MKW_PSP_MUSHROOM_FX
bool GrandPrixItems::LoadBoostChild()
{
    const auto readBank = [](const char* name, auto& data) {
        auto* file = std::fopen(name, "rb");
        if (!file) return false;
        const bool ok = std::fread(data.data(), 1, data.size(), file) == data.size() &&
                        std::fgetc(file) == EOF;
        std::fclose(file);
        return ok;
    };
    if (!readBank("mushroom-boost-emitters.psp", boostChildRecords_) ||
        !readBank("boost-sockets.psp", boostChildSocketData_) ||
        !boostChildSockets_.Bind(boostChildSocketData_)) return false;
    const auto data = std::span<const uint8_t>(boostChildRecords_);
    const auto word = [&](unsigned at) {
        return unsigned(data[at]) | unsigned(data[at + 1]) << 8 |
               unsigned(data[at + 2]) << 16 | unsigned(data[at + 3]) << 24;
    };
    const unsigned at = word(40), size = word(44);
    ItemPickup::EmitterRecord child;
    const unsigned turboOffset = word(24), turboSize = word(28);
    ItemPickup::EmitterRecord turbo;
    boostSmokeReady_ = turboOffset <= data.size() && turboSize <= data.size() - turboOffset &&
        turbo.Bind(data.subspan(turboOffset, turboSize)) && turboStyle_.Bind(turbo) &&
        boostSmoke_.Bind(data, pickupBank_);
    return at <= data.size() && size <= data.size() - at &&
           child.Bind(data.subspan(at, size)) && boostChild_.Bind(child, pickupBank_);
}

void GrandPrixItems::SpawnBoostChild(unsigned racer)
{
    if (!boostChildReady_) return;
    using namespace Kinoko;
    const auto* kart = Kart::KartObjectManager::Instance()->object(racer);
    const unsigned vehicle = unsigned(System::RaceConfig::Instance()->raceScenario().players[racer].vehicle);
    const auto& body = kart->pose();
    const BoostEffects::Affine placement{{{body[0, 0], body[0, 1], body[0, 2], body[0, 3]},
                                          {body[1, 0], body[1, 1], body[1, 2], body[1, 3]},
                                          {body[2, 0], body[2, 1], body[2, 2], body[2, 3]}}};
    const auto start = boostSparks_.size();
    for (unsigned instance = 0; instance < 4; ++instance) {
        const auto socket = boostChildSockets_.Get(vehicle, instance);
        if (!socket) continue;
        const auto transform = BoostEffects::Attach(*socket, placement, placement);
        const ItemPickup::Vec3 origin{transform[0][3], transform[1][3], transform[2][3]};
        ItemPickup::NextEffectSeed(itemEffectsSeed_); // Parent initialization.
        uint32_t childSeed = ItemPickup::NextEffectSeed(itemEffectsSeed_);
        boostChild_.Start(origin, childSeed, [&](auto spark) {
            const auto velocity = spark.velocity;
            const auto direction = [&](unsigned row) {
                return transform[row][0] * velocity.x + transform[row][1] * velocity.y +
                       transform[row][2] * velocity.z;
            };
            spark.velocity = {direction(0), direction(1), direction(2)};
            boostSparks_.push_back(spark);
        });
    }
#if MKW_PSP_RACE_BENCH
    if (qaItemTrace_ && racer == 0)
        RaceLog("item-boost-child racer=%u tick=%u spawned=%u\n",
                racer, frame_, unsigned(boostSparks_.size() - start));
#endif
}
void GrandPrixItems::AdvanceMushroomTurbo(std::span<Kinoko::Kart::KartObject* const> racers)
{
    using Kind = BoostEffects::SmokeMotion::Kind;
    if (!boostSmokeReady_) return;
    std::erase_if(boostTurboParticles_, [&](auto& smoke) { return !boostSmoke_.Tick(smoke.particle); });
    const auto& players = Kinoko::System::RaceConfig::Instance()->raceScenario().players;
    for (unsigned racer = 0; racer < racers.size(); ++racer) {
        const auto& activation = mushroomBoost_[racer];
        if (!activation.serial || !racers[racer]) continue;
        const bool restarted = activation.serial != boostTurboSerial_[racer];
        if (restarted) {
            // 806A3AC4 kills live rk_miniTurbo before recreating its handles.
            std::erase_if(boostTurboParticles_, [&](const auto& smoke) { return smoke.racer == racer; });
            boostTurboSerial_[racer] = activation.serial;
        }
        // 8057F3D8 passes the original 90-tick duration to 806A3AC4.
        // 8069C040 FollowFades at the duration boundary.
        if (activation.Age(frame_) >= 90) continue;
        const auto& body = racers[racer]->pose();
        const BoostEffects::Affine placement{{{body[0, 0], body[0, 1], body[0, 2], body[0, 3]},
                                              {body[1, 0], body[1, 1], body[1, 2], body[1, 3]},
                                              {body[2, 0], body[2, 1], body[2, 2], body[2, 3]}}};
        const unsigned vehicle = unsigned(players[racer].vehicle);
        unsigned emitted = 0;
        for (unsigned instance = 0; instance < 4; ++instance) {
            auto& emitter = boostTurboEmitters_[racer][instance];
            if (restarted) {
                const auto socket = boostChildSockets_.Get(vehicle, instance);
                emitter.socket = socket ? std::optional(BoostEffects::Prepare(*socket)) : std::nullopt;
                if (emitter.socket) {
                    emitter.emission = boostSmoke_.NewEmitter(Kind::Turbo);
                    emitter.seed = ItemPickup::NextEffectSeed(itemEffectsSeed_);
                }
            }
            if (!emitter.socket) continue;
            const auto sample = emitter.emission.Tick();
            if (!sample.births) continue;
            const auto pose = BoostEffects::Attach(*emitter.socket, placement, placement);
            boostSmoke_.EmitAtSocket(Kind::Turbo, sample, emitter.seed, pose, [&](auto particle) {
                boostTurboParticles_.push_back({particle, racer});
                ++emitted;
            });
        }
#if MKW_PSP_RACE_BENCH
        if (qaItemTrace_ && racer == 0 && restarted)
            RaceLog("item-mushroom-turbo racer=%u tick=%u spawned=%u\n", racer, frame_, emitted);
#endif
    }
}

#endif

bool GrandPrixItems::Load()
{
    attachedAwards_.fill(Empty);
    attachedAtInput_ = 0;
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

    boxIndex_.Build(boxCount_, [&](unsigned i) {
        const auto& box = boxCollisions_[i];
        return std::array{box.center.x, box.center.z, box.radius};
    });

    size_t bytes = 0;
    const auto* data = static_cast<const uint8_t*>(
        System::ResourceManager::Instance()->getFile("ItemSlot.bin", &bytes, System::ArchiveId::Core));
    bananaActorsLoaded_ = bananas_.LoadSine();
#if MKW_PSP_PICKUP_FX
    if (auto* file = std::fopen("pickup.ef", "rb")) {
        const auto count = std::fread(pickupData_.data(), 1, pickupData_.size(), file);
        const bool complete = std::fgetc(file) == EOF && !std::ferror(file);
        std::fclose(file);
        if (complete && pickupBank_.Bind(std::span(pickupData_).first(count)))
            pickupPlayback_.Bind(pickupBank_);
#if MKW_PSP_MUSHROOM_FX
            boostChildReady_ = LoadBoostChild();
#endif
    }
#endif
    LoadItemRoute();
    racerCount_ = System::RaceConfig::Instance()->raceScenario().playerCount;
    if (!racerCount_ || racerCount_ > slots_.size()) return false;
#if MKW_PSP_CLOUD_BATCH
    const auto* karts = Kinoko::Kart::KartObjectManager::Instance();
    for (unsigned index = 0; index < racerCount_; ++index) {
        const auto& position = karts->object(index)->pos();
        cloudOwnerMotion_[index].Reset({position.x, position.y, position.z});
    }
#endif
    constexpr unsigned TableBytes = 2 + PositionCount * ItemCount;
    const unsigned tableCount = racerCount_ > 1 ? 2 : 1;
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

const System::MapdataAreaBase* GrandPrixItems::FindItemArea(const Vector3f& position) const
{
    for (const auto* area : sortedItemAreas_) {
        if (area->test(position)) return area;
    }
    return nullptr;
}

void GrandPrixItems::LoadItemRoute()
{
    const auto* map = System::CourseMap::Instance();
    size_t bytes = 0;
    const auto* raw = static_cast<const uint8_t*>(System::ResourceManager::Instance()->getFile(
        "course.kmp", &bytes, System::ArchiveId::Course));
    itemRouteLoaded_ = raw && itemRoute_.Load({raw, bytes});
    if (!itemRouteLoaded_) return;
    sortedItemAreas_.clear();
    // CourseMap has already sorted AREA entries by source priority.
    // Retain that order when filtering the static item-route entries.
    for (unsigned index = 0; index < map->getAreaCount(); ++index) {
        const auto* area = map->getAreaSorted(index);
        if (unsigned(area->type()) == 4) sortedItemAreas_.push_back(area);
    }
    areaItemPoints_.resize(map->getAreaCount());
    itemRouteLoaded_ = itemRouteAreas_.Initialize(itemRoute_, areaItemPoints_,
        [&](Banana::Vector p) -> std::optional<KartItem::RouteArea> {
            if (const auto* area = FindItemArea({p.x, p.y, p.z})) {
                const unsigned index = area->index();
                return KartItem::RouteArea{index, itemRoute_.AreaEnemyPoint(index)};
            }
            return {};
        },
        [&](unsigned index) { return itemRoute_.EnemyPosition(index); });
    if (!itemRouteLoaded_) return;
    racerRoutes_.Reset(itemRoute_);

    if (!bananaActorsLoaded_) return;
    respawnItemCount_ = std::min<unsigned>(map->getJugemPointCount(), respawnItemPoints_.size());
    for (unsigned index = 0; index < respawnItemCount_; ++index) {
        const auto* point = map->getJugemPoint(index);
        const auto& p = point->pos();
        const auto& r = point->rot();
        const auto axes = KartItem::RespawnRotationAxes({r.x, r.y, r.z}, bananas_.ItemSineTable());
        respawnItemPoints_[index] = KartItem::RespawnItemPoint(itemRoute_, {p.x, p.y, p.z}, axes);
    }
}

void GrandPrixItems::UpdateItemRoute(const Kinoko::Kart::KartObject& kart, unsigned index)
{
    if (!itemRouteLoaded_) return;
    const bool respawning = kart.status().onBit(Kinoko::Kart::eStatus::InRespawn);
    if (respawning && !itemRouteRespawning_[index]) {
        const int jugem = System::RaceManager::Instance()->player(index).jugemId();
        if (jugem >= 0 && unsigned(jugem) < respawnItemCount_)
            racerRoutes_.SetRespawnPoint(itemRoute_, index, respawnItemPoints_[jugem]);
    }
    itemRouteRespawning_[index] = respawning;
    const auto& p = kart.pos();
    const auto* area = FindItemArea(p);
    const unsigned areaIndex = area ? unsigned(area->index()) : areaItemPoints_.size();
    racerRoutes_.Step(itemRoute_, index, {p.x, p.y, p.z}, areaIndex, itemRouteAreas_);
}

void GrandPrixItems::AdvanceBoxes()
{
    auto pending = growingOrHiddenBoxes_;
    growingOrHiddenBoxes_ = {};
    while (pending) {
        const unsigned i = pending.Pop();
        auto& box = boxes_[i];
        auto& bounds = boxCollisions_[i];

        float factor = 0;
        if (box.respawn) {
            growingOrHiddenBoxes_.Add(i);
            if (--box.respawn) continue;
        } else {
            // PAL ObjItembox::Update (80828860), normalized to the cooked mesh's rest scale.
            const unsigned age = ++bounds.growthTick;
            if (age < BoxGrowthTicks) growingOrHiddenBoxes_.Add(i);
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

void GrandPrixItems::Step(Kinoko::Kart::KartObject& kart, unsigned raceMs, unsigned position,
                         std::span<const unsigned> fieldPlaces)
{
    ++frame_;
#if MKW_PSP_MUSHROOM_FX
    std::erase_if(boostSparks_, [&](auto& spark) { return !boostChild_.Tick(spark); });
    if (boostChildReady_) {
        for (unsigned racer = 0; racer < racerCount_; ++racer)
            if (mushroomBoost_[racer].serial && mushroomBoost_[racer].tick == frame_)
                SpawnBoostChild(racer);
    }
#endif
    AdvanceBoxes();
#if MKW_PSP_PICKUP_FX
    pickupPlayback_.Tick();
#endif
    if (bananaActorsLoaded_) bananas_.StepActors(raceMs);
    std::array<Kinoko::Kart::KartObject*, PositionCount> racers{};
    if (!System::RaceManager::Instance()->player(0).raceTimer().valid)
        racers[0] = &kart;
    places_[0] = position;
    for (unsigned index = 1; index < racerCount_; ++index) {
        places_[index] = index < fieldPlaces.size() ? fieldPlaces[index] : (position == 1 ? 2 : 1);
        if (!System::RaceManager::Instance()->player(index).raceTimer().valid)
            racers[index] = Kinoko::Kart::KartObjectManager::Instance()->object(index);
    }

    for (unsigned index = 0; index < racerCount_; ++index) {
        if (racers[index] && shockDrops_[index].Active()) UpdateShockDrops(*racers[index], index, raceMs);
    }

    // Item::Manager::Update processes field pickups before updating player roulettes.
    for (unsigned index = 0; index < racerCount_; ++index) {
        if (!racers[index]) continue;
        unsigned awardPlace = places_[index];
#if MKW_PSP_RACE_BENCH
        if (index == 0 && qaPosition_) awardPlace = qaPosition_;
#endif
        UpdateItemRoute(*racers[index], index);
        CollectBoxes(*racers[index], slots_[index], raceMs, awardPlace, index);
    }
#if MKW_PSP_SHELL_BATCH
    UpdateShells(std::span(racers).first(racerCount_), raceMs);
#endif
#if MKW_PSP_THROWABLE_BATCH
    if (bananaActorsLoaded_) UpdateThrowables(std::span(racers).first(racerCount_), raceMs);
#endif
#if MKW_PSP_BLUE_SHELL_BATCH
    if (itemRouteLoaded_) UpdateBlueShell(std::span(racers).first(racerCount_), raceMs);
#endif
    UpdatePow(std::span(racers).first(racerCount_), raceMs);
    if (loopSound_ || sound_) {
        // Kart audio holds the state cues at 8070C318 and 8070C41C.
        for (unsigned index = 0; index < racerCount_; ++index) {
            using Kinoko::Kart::eStatus;
            auto* target = racers[index];
            const bool star = target && target->status().onBit(eStatus::StarItem);
            const bool mega = target && target->status().onBit(eStatus::MegaItem);
            Banana::Vector position{};
            if (target) {
                const auto& p = target->pos();
                position = {p.x, p.y, p.z};
            }
            if (loopSound_) {
                if (star || starSoundActive_[index])
                    loopSound_(soundContext_, 270, index, star ? &position : nullptr);
                if (mega || megaSoundActive_[index])
                    loopSound_(soundContext_, 274, index, mega ? &position : nullptr);
            }
            if (sound_ && target && megaSoundActive_[index] && !mega) {
                // Movement::calcMega plays the return cue when the timer expires (80580E54).
                sound_(soundContext_, 275, index, &position);
            }
            starSoundActive_[index] = star;
            megaSoundActive_[index] = mega;
        }
    }
    for (unsigned index = 0; index < racerCount_; ++index) {
        if (!lightningRecoveryPending_[index]) continue;
        auto* target = racers[index];
        using Kinoko::Kart::eStatus;
        if (target && target->status().onBit(eStatus::Shocked)) continue;
        lightningRecoveryPending_[index] = false;
        if (!target || target->status().onBit(eStatus::TriggerRespawn, eStatus::BeforeRespawn,
                eStatus::InRespawn, eStatus::AfterRespawn))
            continue;
        if (sound_) {
            // Kart::Movement::calcShock ends the timer and starts 278 at 805809E0.
            const auto& p = target->pos();
            const Banana::Vector position{p.x, p.y, p.z};
            sound_(soundContext_, 278, index, &position);
        }
    }
#if MKW_PSP_BLOOPER_BATCH
    if (const unsigned blooperOwner = blooper_.Tick(); blooperOwner != KartItem::NoRacer)
        ApplyBlooper(blooperOwner, raceMs);
    using Kinoko::Kart::eStatus;
    const bool rejectsInk = kart.status().onBit(eStatus::BeforeRespawn, eStatus::TriggerRespawn,
        eStatus::InCannon, eStatus::InRespawn, eStatus::AfterRespawn, eStatus::StarItem,
        eStatus::MegaItem, eStatus::BulletBillItem);
    const auto screenCue = blooperScreen_.Tick(frame_, rejectsInk);
    if (screenCue.startedAttack) {
        if (sound_) sound_(soundContext_, 294, 0, nullptr); // GessoMgr::Update, 807A9500.
        Log("item-blooper-screen-attack", 0, raceMs);
    }
    if (screenCue.startedExit) Log("item-blooper-screen-exit", 0, raceMs);
#endif
#if MKW_PSP_CLOUD_BATCH
    UpdateCloud(raceMs);
    // Item::Manager::Update (80799850) updates holders before Item::Player,
    // so each Cloud update uses the displacement saved on the previous tick.
    const auto* cloudKarts = Kinoko::Kart::KartObjectManager::Instance();
    for (unsigned index = 0; index < racerCount_; ++index) {
        const auto& position = cloudKarts->object(index)->pos();
        cloudOwnerMotion_[index].Update({position.x, position.y, position.z});
    }
#endif
    for (unsigned index = 0; index < racerCount_; ++index) {
        if (!racers[index]) continue;
        if (bananaActorsLoaded_) {
#if MKW_PSP_TRIPLE_BANANA_BATCH
            const bool pressed = !shockDrops_[index].Active() &&
                Kinoko::Item::ItemDirector::Instance()->kartItem(index).itemPressAccepted();
            bananas_.StepOwner(*racers[index], index, raceMs, pressed, !shockDrops_[index].Active());
#else
            bananas_.StepOwner(*racers[index], index, raceMs, false, !shockDrops_[index].Active());
#endif
        }
        if (attachedAwards_[index] != Empty && !HeldActorCount(index))
            attachedAwards_[index] = Empty;
        UpdateSlot(*racers[index], slots_[index], raceMs, index);
    }
#if MKW_PSP_MUSHROOM_FX
    AdvanceMushroomTurbo(std::span(racers).first(racerCount_));
#endif

    // Wii Player::Update marks the local roulette active each tick (80797FD0).
    // RSARPlayer holds cue 226 while that flag is set (807157E8).
    if (loopSound_) {
        const bool rolling = slots_[0].rolling;
        if (rolling || rouletteSoundActive_) {
            constexpr Banana::Vector NonSpatial{};
            loopSound_(soundContext_, 226, 0, rolling ? &NonSpatial : nullptr);
        }
        rouletteSoundActive_ = rolling;
    }
#if MKW_PSP_SHELL_KART_HULL
    if (bananaActorsLoaded_ && bananas_.HasPlacedContacts()) {
        for (unsigned index = 0; index < racerCount_; ++index) {
            if (!racers[index]) continue;
            bananas_.ResolvePlacedContacts(*racers[index], index, raceMs, KartItem::CheckNativeContact, PspGrandPrixItemHit,
                [](auto& target) { target.action()->start(Kinoko::Kart::Action::SpinOnce); });
        }
    }
#endif
}

#if MKW_PSP_SHELL_BATCH
void GrandPrixItems::UpdateShells(std::span<Kinoko::Kart::KartObject* const> racers, unsigned raceMs)
{
    if (!itemRouteLoaded_) return;
    std::array<Banana::Vector, PositionCount> positions{};
    const auto target = [&](unsigned index) -> RedShell::HomingTarget {
        if (index >= racers.size() || !racers[index]) return {nullptr, 0xff};
        return {&positions[index], racerRoutes_.Sample(index).point};
    };
    for (unsigned index = 0; index < racers.size(); ++index) {
        if (!racers[index]) continue;
        const auto& position = racers[index]->pos();
        positions[index] = {position.x, position.y, position.z};
    }
    shellHolder_.TickLaunched([&](KartItem::ShellActor& actor, unsigned owner, unsigned objectSlot) {
        const auto result = KartItem::UpdateShellActor(actor, itemRoute_, target(actor.target), raceMs, [&] {
            if (sound_) sound_(soundContext_, 249, owner, &actor.movement.flight.position); // 807B54F4, 807B62B8 and 807B64F8.
        });
        // ObjKouraGreen::Update (807AEC64) and ObjKouraRed::Update (807AA87C)
        // hold their movement cues on the shell actor for each active update.
        if (loopSound_) {
            const bool alive = result == KartItem::ShellFlightResult::Continue;
            const unsigned movementCue = actor.objectId == 0 ? 248 : 247;
            loopSound_(soundContext_, movementCue, PositionCount + objectSlot,
                       alive ? &actor.movement.flight.position : nullptr);
        }
        if (sound_ && result != KartItem::ShellFlightResult::Continue) {
            // Both shell object rows name cue 250 at +96 for non-kart removal
            // and cue 251 at +100 for kart contact (807A6560 and 807A6614).
            const unsigned cue = result == KartItem::ShellFlightResult::KartContact ? 251 : 250;
            sound_(soundContext_, cue, owner, &actor.movement.flight.position);
        }
        return result;
    });
    for (unsigned index = 0; index < racers.size(); ++index) {
        if (!racers[index]) {
            shellHolder_.RemoveTether(index);
            continue;
        }
        const auto& kart = *racers[index];
        auto& sample = shellSamples_[index];
        sample = shellOwners_[index].Sample(kart);
        if (kart.status().onBit(Kinoko::Kart::eStatus::InRespawn)) {
            shellHolder_.RemoveTether(index);
            continue;
        }
        auto& item = Kinoko::Item::ItemDirector::Instance()->kartItem(index);
        shellHolder_.TickOwner(index, sample.frame, sample.stickY, sample.buttonHeld, sample.releaseAllowed && !shockDrops_[index].Active(),
            sample.orbit, !shockDrops_[index].Active() && item.itemPressAccepted(),
            [&](KartItem::ShellActor& actor, const KartItem::ShellTether& tether) {
                KartItem::LaunchHeldShell(actor, tether, sample, index, itemRoute_,
                    racerRoutes_.Sample(index), std::span(places_).first(racerCount_), target);
                RaceLog("item-shell-release object=%u racer=%u target=%u race_ms=%u\n",
                        actor.objectId, index, actor.target, raceMs);
            });
    }
#if MKW_PSP_SHELL_KART_HULL
    if (!shellHolder_.HasLaunchedContacts()) return;
    for (unsigned index = 0; index < racers.size(); ++index) {
        if (!racers[index]) continue;
        auto& kart = *racers[index];
        using Kinoko::Kart::eStatus;
        const auto ignoresItems = static_cast<eStatus>(4 * 32 + 3);
        if (kart.status().onBit(ignoresItems)) continue;
        shellHolder_.ResolveLaunchedContacts(index,
            [&](const KartItem::ContactActor& actor, unsigned target) {
                return KartItem::CheckNativeContact(actor, kart, uint8_t(target));
            },
            [&](unsigned objectId, unsigned owner, bool credit) {
                if (credit) PspGrandPrixItemHit(owner);
                if (sound_) {
                    const auto& p = kart.pos();
                    const Banana::Vector position{p.x, p.y, p.z};
                    sound_(soundContext_, 271, index, &position); // Kart::Collision::CheckItemCollision.
                }
                const auto rejectsShell = static_cast<eStatus>(2 * 32 + 15);
                if (kart.status().offBit(rejectsShell) &&
                    kart.action()->start(Kinoko::Kart::Action::ForwardLaunch))
                    RaceLog("item-shell-hit object=%u owner=%u target=%u race_ms=%u\n",
                            objectId, owner, index, raceMs);
            });
    }
#endif

}
#endif

#if MKW_PSP_THROWABLE_BATCH
void GrandPrixItems::UpdateThrowables(std::span<Kinoko::Kart::KartObject* const> racers, unsigned raceMs)
{
    throwables_.Step(bananas_.ItemSineTable(), [&](unsigned owner, Banana::Vector center) {
        float closest = std::numeric_limits<float>::infinity();
        for (unsigned index = 0; index < racers.size(); ++index) {
            if (index == owner || !racers[index]) continue;
            using Kinoko::Kart::eStatus;
            // ObjBomb's 807A5D88 proximity check calls Kart::Link::IsRespawning
            // (80591314), including the original bit 19 of status word 2.
            constexpr auto respawnTransition = static_cast<eStatus>(83);
            if (racers[index]->status().onBit(eStatus::TriggerRespawn, eStatus::InRespawn,
                                             eStatus::AfterRespawn, respawnTransition)) continue;
            const auto& position = racers[index]->pos();
            const float x = center.x - position.x, y = center.y - position.y, z = center.z - position.z;
            closest = std::min(closest, x * x + y * y + z * z);
        }
        return closest;
    }, [&](unsigned owner, Banana::Vector center) {
        if (sound_) sound_(soundContext_, 265, owner, &center); // Bob-omb blast, 807A45E0.
        RaceLog("item-bomb-fuse-expired racer=%u xyz=%.3f,%.3f,%.3f race_ms=%u\n",
                owner, double(center.x), double(center.y), double(center.z), raceMs);
    }, [&](unsigned objectId, unsigned owner, Banana::Vector position) {
        // ObjThrowable::OnFinishThrow (807B6910) reads object row +104.
        const unsigned cue = objectId == KartItem::ThrowableRace::BombObject ? 263 : 266;
        if (sound_) sound_(soundContext_, cue, owner, &position);
        RaceLog("item-throwable-land object=%u racer=%u race_ms=%u\n", objectId, owner, raceMs);
    });
    auto& rng = System::RaceManager::Instance()->random();
    for (unsigned index = 0; index < racers.size(); ++index) {
        auto* kart = racers[index];
        if (!kart || kart->status().onBit(Kinoko::Kart::eStatus::InRespawn)) {
            throwables_.RemoveTether(index);
            continue;
        }
        auto& sample = throwableSamples_[index];
        sample = throwableOwners_[index].Sample(*kart);
        if (shockDrops_[index].Active()) sample.releaseAllowed = false;
        throwables_.StepOwner(index, sample, raceMs, [&](float limit) { return rng.getF32(limit); }, [&] {
            if (sound_) sound_(soundContext_, 256, index, nullptr); // ObjBomb and ObjFIB initial position.
        });
    }
#if MKW_PSP_SHELL_KART_HULL
    if (!throwables_.HasContacts()) return;
    for (unsigned target = 0; target < racers.size(); ++target) {
        auto* kart = racers[target];
        if (!kart) continue;
        using Kinoko::Kart::eStatus;
        constexpr auto RejectsItems = static_cast<eStatus>(4 * 32 + 3);
        const auto& status = kart->status();
        if (status.onBit(RejectsItems)) continue;
        const bool protectedKart = status.onBit(eStatus::StarItem, eStatus::MegaItem, eStatus::BulletBillItem);
        const auto checkHull = [&](const KartItem::ContactActor& actor, unsigned index) {
            return KartItem::CheckNativeContact(actor, *kart, uint8_t(index));
        };
        if (!protectedKart) {
            throwables_.ResolveBombBlastContacts(target, checkHull, [&](unsigned owner) {
                if (!kart->action()->start(Kinoko::Kart::Action::ExplosionLoseItem)) return false;
                LoseItemFromDamage(target, owner);
                RaceLog("item-bomb-blast-hit owner=%u target=%u race_ms=%u\n", owner, target, raceMs);
                return true;
            }, PspGrandPrixItemHit);
        }
        throwables_.ResolveFakeBoxContacts(target, checkHull, [&](unsigned owner) {
            // Wii HandleFibCollision (8057325C) cues the struck kart.
            const auto& p = kart->pos();
            const Banana::Vector position{p.x, p.y, p.z};
            if (sound_) sound_(soundContext_, 271, target, &position); // Kart::Collision::CheckItemCollision.
            // HandleFibCollision also checks status word 1 bit 27
            // (8057330C), used while the kart is being rejected by the road.
            if (protectedKart || status.onBit(eStatus::RejectRoad)) {
                if (sound_) sound_(soundContext_, 269, target, &position);
                return false;
            }
            if (sound_) sound_(soundContext_, 268, target, &position);
            if (!kart->action()->start(Kinoko::Kart::Action::ForwardLaunch)) return false;
            RaceLog("item-fake-box-hit owner=%u target=%u race_ms=%u\n", owner, target, raceMs);
            return true;
        }, PspGrandPrixItemHit);
    }
#endif
}
#endif

#if MKW_PSP_BLUE_SHELL_BATCH
unsigned GrandPrixItems::BlueShellTarget(unsigned owner) const
{
    std::array<unsigned, PositionCount> racersByPlace;
    racersByPlace.fill(KartItem::NoRacer);
    std::array<KartItem::PowerRacer, PositionCount> field{};
    for (unsigned index = 0; index < racerCount_; ++index) {
        const auto place = places_[index];
        if (place >= 1 && place <= racerCount_ && racersByPlace[place - 1] == KartItem::NoRacer)
            racersByPlace[place - 1] = index;
        field[index].finished = System::RaceManager::Instance()->player(index).raceTimer().valid;
    }
    return KartItem::BlueShellTarget(owner, false, false, std::span(racersByPlace).first(racerCount_),
                                     std::span(field).first(racerCount_));
}

bool GrandPrixItems::UseBlueShell(Kinoko::Kart::KartObject& kart, unsigned owner, unsigned raceMs)
{
    const auto initial = racerRoutes_.Sample(owner);
    if (!itemRouteLoaded_ || initial.point == KartItem::RouteData::PointLinks::NoPoint ||
        blueShellOwner_ != RedShell::NoTarget)
        return false;
    const unsigned target = BlueShellTarget(owner);
    const auto sample = blueShellOwnerSample_.Sample(kart);
    auto* manager = Kinoko::Kart::KartObjectManager::Instance();
    Banana::Vector targetPosition{};
    RedShell::HomingTarget targetRoute{nullptr, KartItem::RouteData::PointLinks::NoPoint};
    if (target < racerCount_) {
        const auto& pos = manager->object(target)->pos();
        targetPosition = {pos.x, pos.y, pos.z};
        targetRoute = {&targetPosition, racerRoutes_.Sample(target).point};
    }
    KartItem::LaunchBlueShell(blueShell_, sample.frame.kartCenter, sample, itemRoute_, initial,
                              target, targetRoute, 0);
    blueShellOwner_ = owner;
    blueShellSamePointTarget_ = RedShell::NoTarget;
    RaceLog("item-blue-launch owner=%u target=%u point=%u race_ms=%u\n",
            owner, target, unsigned(initial.point), raceMs);
    return true;
}

void GrandPrixItems::UpdateBlueShell(std::span<Kinoko::Kart::KartObject* const> racers, unsigned raceMs)
{
    if (blueShellOwner_ == RedShell::NoTarget) return;
    auto& actor = blueShell_.shell;
    auto& flight = blueShell_.flight;
    auto& movement = actor.movement;
    using Phase = KartItem::BlueShellFlight::Phase;
    // PAL route and home updates hold 259. Dive and hover hold 260.
    // 807AD5EC, 807AD824, 807AD958, 807ADC5C.
    const auto updateSound = [&](unsigned cue) {
        if (!loopSound_) return;
        if (blueShellLoop_ && blueShellLoop_ != cue)
            loopSound_(soundContext_, blueShellLoop_, blueShellOwner_, nullptr);
        if (cue) loopSound_(soundContext_, cue, blueShellOwner_, &movement.flight.position);
        blueShellLoop_ = cue;
    };
    const auto vector = [](const auto& v) -> Banana::Vector { return {v.x, v.y, v.z}; };
    if (flight.phase == Phase::Route) {
        actor.target = BlueShellTarget(blueShellOwner_);
        auto* kart = actor.target < racers.size() ? racers[actor.target] : nullptr;
        const auto targetPosition = kart ? vector(kart->pos()) : Banana::Vector{};
        const auto point = kart ? racerRoutes_.Sample(actor.target).point : KartItem::RouteData::PointLinks::NoPoint;
        const auto result = KartItem::AdvanceBlueShellRoute(blueShell_, itemRoute_,
            {kart ? &targetPosition : nullptr, point});
        if (result != KartItem::ShellFlightResult::Continue) {
            updateSound(0);
            blueShellOwner_ = RedShell::NoTarget;
            return;
        }
        updateSound(259);
        if (!kart) return;
        using Kinoko::Kart::eStatus;
        const bool blocked = kart->status().onBit(eStatus::TriggerRespawn, eStatus::InRespawn,
            eStatus::InCannon, eStatus::CannonStart);
        const auto& step = actor.homing.Route().current;
        if (KartItem::CanAcquireBlueShellTarget({targetPosition, actor.target, point, blocked},
                movement.flight.position, step.position, step.point, blueShellSamePointTarget_)) {
            flight.speed = movement.speed;
            flight.BeginHoming();
            RaceLog("item-blue-homing owner=%u target=%u race_ms=%u\n",
                    blueShellOwner_, actor.target, raceMs);
        }
        return;
    }

    if (flight.phase == Phase::Explosion) {
        const auto cues = flight.StepExplosion();
#if MKW_PSP_SHELL_KART_HULL
        if (flight.blast.age < 30) {
            for (unsigned target = 0; target < racers.size(); ++target) {
                auto* kart = racers[target];
                if (!kart || !flight.blast.CanHit(target)) continue;
                constexpr float radius = PspItemSource::ObjectShapes[5].releasedOuterRadius;
                const KartItem::ContactActor blast{movement.flight.position, radius * flight.blast.scale,
                    0, 0, uint8_t(blueShellOwner_), true};
                if (KartItem::CheckNativeContact(blast, *kart, uint8_t(target)) &&
                    kart->action()->start(Kinoko::Kart::Action::ExplosionLoseItem)) {
                    flight.blast.MarkHit(target);
                    if (KartItem::AwardsContactMerit(blast.flags, blueShellOwner_, target))
                        PspGrandPrixItemHit(blueShellOwner_);
                    LoseItemFromDamage(target, blueShellOwner_);
                    RaceLog("item-blue-hit owner=%u target=%u race_ms=%u\n", blueShellOwner_, target, raceMs);
                }
            }
        }
#endif
        if (!cues.active) blueShellOwner_ = RedShell::NoTarget;
        return;
    }

    if (actor.target >= racers.size() || !racers[actor.target]) {
        updateSound(0);
        blueShellOwner_ = RedShell::NoTarget;
        return;
    }
    const auto& kart = *racers[actor.target];
    const auto steer = [&](float response, float speed, float orbitRadius, float blend,
                           uint16_t orbitRotation, bool avoidReversal) {
        const auto sample = KartItem::StepBlueShellSteering({movement.flight.position, movement.flight.velocity,
            vector(kart.pos()), vector(kart.move()->dir()), vector(kart.move()->smoothedUp()), avoidReversal},
            speed, orbitRadius, response, blend, orbitRotation);
        movement.flight = {sample.position, sample.followVelocity};
        return sample.offset;
    };

    updateSound(flight.phase == Phase::Home ? 259 : 260);
    if (flight.phase == Phase::Home) {
        flight.StepHoming([&](float response, float speed, float orbitRadius) {
            return steer(response, speed, orbitRadius, .125f, 0, true);
        });
        if (flight.phase == Phase::Dive)
            RaceLog("item-blue-dive-start owner=%u target=%u race_ms=%u\n",
                    blueShellOwner_, actor.target, raceMs);
    } else if (flight.phase == Phase::Dive) {
        using Kinoko::Kart::eStatus;
        if (flight.StepDive(kart.status().onBit(eStatus::InCannon),
                [&](float response, float speed, float orbitRadius, uint16_t rotation) {
                    steer(response, speed, orbitRadius, .5f, rotation, false);
                })) {
            RaceLog("item-blue-hover owner=%u target=%u race_ms=%u\n",
                    blueShellOwner_, actor.target, raceMs);
        }
    } else if (flight.StepHover([&](float speed, float response) {
                   steer(response, speed, 0.f, .5f, 0, false);
               })) {
        flight.BeginExplosion(actor.launch.scale);
        updateSound(0);
        if (sound_) sound_(soundContext_, 261, blueShellOwner_, &movement.flight.position); // 807AE180
        RaceLog("item-blue-blast owner=%u target=%u race_ms=%u\n",
                blueShellOwner_, actor.target, raceMs);
    }
    KartItem::StepShellModel(actor);
}
#endif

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
    const PickupSweepBounds sweep(collision);
    unsigned effectBox = boxCount_;
    auto candidates = boxIndex_.Candidates({sweep.left, sweep.near}, {sweep.right, sweep.far}, sweep.maxRadius);
    while (candidates) {
        const unsigned i = candidates.Pop();
        auto& box = boxes_[i];
        auto& bounds = boxCollisions_[i];
        if (box.respawn || bounds.growthTick < BoxCollisionGrowthTick ||
            !HitsBox(collision, bounds.center, bounds.radius)) continue;

        // PAL ObjItembox hides and restarts its timer even when the slot rejects an award.
        box.respawn = BoxRespawnFrames;
        bounds.growthTick = 0;
        growingOrHiddenBoxes_.Add(i);
        effectBox = i;
        if (boxSound_) {
            // Both Wii Itembox::OnCollision paths start cue 244 on the box actor.
            const Banana::Vector source{bounds.center.x, bounds.center.y, bounds.center.z};
            boxSound_(soundContext_, i, index, source);
        }
        if (slot.held != Empty || slot.rolling) {
#if MKW_PSP_RACE_BENCH
            if (qaItemTrace_)
                Log(index ? "item-rival-box-contact" : "item-box-contact", i, raceMs);
#endif
            continue;
        }
        slot.award = RollAward(std::clamp(position, 1u, PositionCount), index != 0);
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
        pickupCues_[index] = boxBreaks_[effectBox];
#if MKW_PSP_PICKUP_FX
        pickupPlayback_.Emit({center.x, center.y, center.z}, itemEffectsSeed_);
#endif
#if MKW_PSP_RACE_BENCH
        if (qaItemTrace_)
            RaceLog("item-box-break box=%u tick=%u racer=%u\n", effectBox, frame_, index);
#endif
    }
}

void GrandPrixItems::UpdatePow(std::span<Kinoko::Kart::KartObject* const> racers, unsigned raceMs)
{
    const auto cues = pow_.Advance();
    // Wii PowMgr::CreateShockwave (807B20BC) plays one race-wide cue per wave.
    if (cues.shockwave && sound_)
        sound_(soundContext_, 284 + cues.shockwave, pow_.Owner(), nullptr);
    for (unsigned index = 0; index < racers.size(); ++index) {
        auto* racer = racers[index];
        if (!racer) continue;
        if (racer->action()->takePowHit()) {
            if (!powMeritCredited_) {
                // PowMgr::Update credits once if any racer accepts this wave.
                PspGrandPrixItemHit(pow_.Owner());
                powMeritCredited_ = true;
            }
            slots_[index] = {};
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

#if MKW_PSP_CLOUD_BATCH
void GrandPrixItems::OnCloudKartContact(unsigned first, unsigned second)
{
    if (cloudOwner_ != first && cloudOwner_ != second) return;
    const unsigned target = cloudOwner_ == first ? second : first;
    if (target >= racerCount_ || System::RaceManager::Instance()->player(target).raceTimer().valid)
        return;
    auto* manager = Kinoko::Kart::KartObjectManager::Instance();
    auto& source = *manager->object(cloudOwner_);
    auto& destination = *manager->object(target);
    using Kinoko::Kart::eStatus;
    constexpr auto Star = static_cast<eStatus>(63);
    constexpr auto Mega = static_cast<eStatus>(79);
    constexpr auto SourceActionGate = static_cast<eStatus>(91);
    if (destination.status().onBit(eStatus::TriggerRespawn, eStatus::BeforeRespawn, eStatus::InRespawn,
            eStatus::AfterRespawn, eStatus::RespawnKillY, Star, Mega, SourceActionGate) ||
        !cloudClock_.Transfer())
        return;
    source.status().resetBit(CloudStatus);
    destination.status().setBit(CloudStatus);
    if (slots_[cloudOwner_].held == ThunderCloud) slots_[cloudOwner_] = {};
    RaceLog("item-cloud-transfer owner=%u target=%u age=%u frame=%u\n",
            cloudOwner_, target, cloudClock_.age, frame_);
    // ObjKumo::807B1108 retains the last previous owner at +420.
    previousCloudOwner_ = cloudOwner_;
    cloudOwner_ = target;
    cloudFollow_.Transfer();
    if (sound_) sound_(soundContext_, 289, target, &cloudPosition_); // 807B1108
}

void GrandPrixItems::UpdateCloud(unsigned raceMs)
{
    if (cloudOwner_ == KartItem::NoRacer) return;
    auto& kart = *Kinoko::Kart::KartObjectManager::Instance()->object(cloudOwner_);
    const auto cues = cloudClock_.Tick();
    const auto& point = kart.pos();
    cloudPosition_ = cloudFollow_.Step({
        {point.x, point.y, point.z}, cloudOwnerMotion_[cloudOwner_].Displacement(),
        kart.move()->hopPosY(), false, kart.status().onBit(Kinoko::Kart::eStatus::InCannon),
    }, cloudClock_.age);
    ++cloudVisualTick_;
    if (cues.warningDue && sound_)
        sound_(soundContext_, 291, cloudOwner_, &cloudPosition_); // 807B021C
    if (cues.shockDue) {
        if (sound_) sound_(soundContext_, 292, cloudOwner_, &cloudPosition_); // ObjKumo::Update.
        kart.status().resetBit(CloudStatus);
        // The authored strike branches credit the last previous owner, if any.
        if (previousCloudOwner_ != KartItem::NoRacer) PspGrandPrixItemHit(previousCloudOwner_);
        // 807987EC dispatches 805805EC, which invokes the shared shock action.
        if (ApplyShock(cloudOwner_, 612) == ShockResult::Shrunk)
            RaceLog("item-cloud-shock racer=%u race_ms=%u\n", cloudOwner_, raceMs);
    }
    if (cues.finishDue) {
        if (sound_) sound_(soundContext_, 290, cloudOwner_, &cloudPosition_); // 807B0630
        if (slots_[cloudOwner_].held == ThunderCloud) slots_[cloudOwner_] = {};
        cloudOwner_ = KartItem::NoRacer;
        previousCloudOwner_ = KartItem::NoRacer;
    }
}
#endif

#if MKW_PSP_POWER_BATCH
void GrandPrixItems::OnStarKartContact(unsigned first, unsigned second)
{
    if (first >= racerCount_ || second >= racerCount_) return;
    using namespace Kinoko::Kart;
    auto* manager = KartObjectManager::Instance();
    auto& a = *manager->object(first);
    auto& b = *manager->object(second);
    const bool firstStar = a.status().onBit(eStatus::StarItem);
    if (firstStar == b.status().onBit(eStatus::StarItem) ||
        a.status().onBit(eStatus::BulletBillItem) || b.status().onBit(eStatus::BulletBillItem))
        return;
    const unsigned owner = firstStar ? first : second;
    const unsigned victim = firstStar ? second : first;
    if (System::RaceManager::Instance()->player(victim).raceTimer().valid) return;

    KartBodyOverlap overlap;
    if (!CheckKartBodyOverlap(*a.physics()->hitboxGroup(), *b.physics()->hitboxGroup(), overlap)) return;
    auto direction = overlap.separation.min + overlap.separation.max;
    direction.normalise();
    auto& hit = firstStar ? b : a;
    // CheckKartCollision's Star branches at 80570030 and 80570208
    // assign the signed contact axis before starting action 3 on the victim.
    hit.action()->setHitDepth(firstStar ? direction : -direction);
    if (!hit.action()->start(Action::AwayFlipOnce)) return;
    PspGrandPrixItemHit(owner);
    LoseItemFromDamage(victim, owner);
    if (sound_) {
        const auto& p = hit.pos();
        const Banana::Vector position{p.x, p.y, p.z};
        sound_(soundContext_, 272, victim, &position);
    }
    RaceLog("item-star-kart-hit owner=%u target=%u frame=%u\n", owner, victim, frame_);
}

#if MKW_PSP_GP_MERIT_HOOKS
void GrandPrixItems::OnMegaKartContact(unsigned first, unsigned second)
{
    if (first >= racerCount_ || second >= racerCount_) return;
    using namespace Kinoko::Kart;
    auto* manager = KartObjectManager::Instance();
    auto& a = *manager->object(first);
    auto& b = *manager->object(second);
    const bool firstMega = a.status().onBit(eStatus::MegaItem);
    if (firstMega == b.status().onBit(eStatus::MegaItem) ||
        a.status().onBit(eStatus::StarItem, eStatus::BulletBillItem) ||
        b.status().onBit(eStatus::StarItem, eStatus::BulletBillItem))
        return;
    const unsigned owner = firstMega ? first : second;
    const unsigned victim = firstMega ? second : first;
    if (System::RaceManager::Instance()->player(victim).raceTimer().valid) return;
    auto& hit = firstMega ? b : a;
    // PAL CheckKartCollision dispatches damage slot 13 in its two Mega cases.
    if (!hit.action()->start(Action::MegaCrushLoseItem)) return;
    PspGrandPrixItemHit(owner);
    LoseItemFromDamage(victim, owner);
    RaceLog("item-mega-kart-hit owner=%u target=%u frame=%u\n", owner, victim, frame_);
}
#endif
#endif

#if MKW_PSP_POWER_BATCH || MKW_PSP_BULLET_BATCH || MKW_PSP_BLUE_SHELL_BATCH || MKW_PSP_THROWABLE_BATCH
void GrandPrixItems::LoseItemFromDamage(unsigned racer, unsigned attacker)
{
    auto& slot = slots_[racer];
    // Item::Player::LoseItemFromDmg cancels a live roulette separately
    // from PlayerInventory. The active Thunder Cloud is exempt.
    if (slot.rolling) {
        slot = {};
        RaceLog("item-damage-roulette-clear racer=%u attacker=%u frame=%u\n", racer, attacker, frame_);
    }
    if (slot.held != Empty && slot.held != ThunderCloud) {
        const unsigned lost = slot.held;
        if (HasNativeCharges(lost))
            Kinoko::Item::ItemDirector::Instance()->kartItem(racer).inventory().clear();
        slot = {};
        RaceLog("item-damage-inventory-clear racer=%u attacker=%u id=%u frame=%u\n",
                racer, attacker, lost, frame_);
    }

    // PlayerObj::LoseItem checks each held entity against the source
    // kart. Keep remaining chain or orbit entries through a partial hit.
    const auto loseTether = [&](auto& holder) {
        if (!holder.Tethered(racer)) return false;
#if MKW_PSP_SHELL_KART_HULL
        if (attacker >= racerCount_ || attacker == racer) return true;
        auto& source = *Kinoko::Kart::KartObjectManager::Instance()->object(attacker);
        const auto detached = holder.DetachDamageContacts(racer, attacker,
            [&](const KartItem::ContactActor& actor, unsigned target) {
                return KartItem::CheckNativeContact(actor, source, uint8_t(target));
            });
        if (detached) {
            RaceLog("item-damage-tether-detach racer=%u attacker=%u item=%u count=%u frame=%u\n",
                    racer, attacker, unsigned(attachedAwards_[racer]), detached, frame_);
            if (!holder.Tethered(racer)) attachedAwards_[racer] = Empty;
        }
#endif
        return true;
    };
    if (loseTether(bananas_)) return;
#if MKW_PSP_SHELL_BATCH
    if (loseTether(shellHolder_)) return;
#endif
#if MKW_PSP_THROWABLE_BATCH
    loseTether(throwables_);
#endif
}
#endif

unsigned GrandPrixItems::HeldActorCount(unsigned racer) const
{
    unsigned held = bananas_.HeldCount(racer);
#if MKW_PSP_SHELL_BATCH
    held += shellHolder_.HeldCount(racer);
#endif
#if MKW_PSP_THROWABLE_BATCH
    held += unsigned(throwables_.Tethered(racer));
#endif
    return held;
}

void GrandPrixItems::StoreAttachment(unsigned racer, Slot& slot)
{
    attachedAwards_[racer] = static_cast<uint8_t>(slot.held);
    slot = {};
}

void GrandPrixItems::PrepareItemInput()
{
    attachedAtInput_ = 0;
    auto* director = Kinoko::Item::ItemDirector::Instance();
    for (unsigned racer = 0; racer < racerCount_; ++racer) {
        const bool attached = attachedAwards_[racer] != Empty && HeldActorCount(racer);
        attachedAtInput_ |= unsigned(attached) << racer;
        // Item::Player::Update 80797E44 resolves an attached actor before
        // considering the pending inventory or a roulette press.
        director->kartItem(racer).setInventoryUseBlocked(attached);
    }
}

void GrandPrixItems::UpdateShockDrops(Kinoko::Kart::KartObject& kart, unsigned racer, unsigned raceMs)
{
    const unsigned count = HeldActorCount(racer);
    if (!shockDrops_[racer].Tick(count)) return;
    if (const unsigned bananas = bananas_.HeldCount(racer)) {
        bananas_.DropAfterShock(racer, kart, bananas);
    } else {
#if MKW_PSP_SHELL_BATCH || MKW_PSP_THROWABLE_BATCH
        const auto vector = [](const auto& v) { return Banana::Vector{v.x, v.y, v.z}; };
        const auto position = vector(kart.pos());
        const auto motion = vector(kart.velocity());
        const auto up = vector(kart.bodyUp());
#if MKW_PSP_SHELL_BATCH && MKW_PSP_THROWABLE_BATCH
        if (shellHolder_.Tethered(racer))
            shellHolder_.DropAfterShock(racer, position, motion, up);
        else
            throwables_.DropAfterShock(racer, position, motion, up);
#elif MKW_PSP_SHELL_BATCH
        shellHolder_.DropAfterShock(racer, position, motion, up);
#else
        throwables_.DropAfterShock(racer, position, motion, up);
#endif
#endif
    }
    if (!HeldActorCount(racer)) attachedAwards_[racer] = Empty;
    RaceLog("item-shock-drop racer=%u remaining=%u frame=%u race_ms=%u\n",
            racer, count - 1, frame_, raceMs);
}

GrandPrixItems::ShockResult GrandPrixItems::ApplyShock(unsigned racer, unsigned duration)
{
    if (System::RaceManager::Instance()->player(racer).raceTimer().valid)
        return ShockResult::Rejected;
    auto& kart = *Kinoko::Kart::KartObjectManager::Instance()->object(racer);
    using Kinoko::Kart::eStatus;
    // Shared Movement::ApplyShockEffect gates at 805807B8 and 805807DC.
    if (kart.status().onBit(eStatus::TriggerRespawn, eStatus::InCannon, eStatus::CannonStart,
                           eStatus::InRespawn, eStatus::AfterRespawn, eStatus::StarItem,
                           eStatus::BulletBillItem))
        return ShockResult::Rejected;
    if (kart.status().onBit(eStatus::MegaItem)) {
        // 80580804 unwinds Mega and returns before shrink and item loss.
        kart.move()->cancelMegaFromShock();
        if (loopSound_ && megaSoundActive_[racer])
            loopSound_(soundContext_, 274, racer, nullptr);
        megaSoundActive_[racer] = false;
        if (sound_) {
            const auto& p = kart.pos();
            const Banana::Vector position{p.x, p.y, p.z};
            sound_(soundContext_, 275, racer, &position);
        }
        return ShockResult::CancelledMega;
    }
    kart.move()->applyShrink(duration);
    lightningRecoveryPending_[racer] = kart.status().onBit(eStatus::Shocked);
    // PlayerObj::LoseItem schedules held reason-12 drops at 807954BC.
    if (HeldActorCount(racer)) shockDrops_[racer].Start();
#if MKW_PSP_CLOUD_BATCH
    if (racer == cloudOwner_ && slots_[racer].held == ThunderCloud)
        return ShockResult::Shrunk;
#endif
    Kinoko::Item::ItemDirector::Instance()->kartItem(racer).inventory().clear();
    slots_[racer] = {};
    return ShockResult::Shrunk;
}

void GrandPrixItems::UseLightning(unsigned racer, unsigned raceMs)
{
    bool affected = false;
    // ObjThunder::ApplyToPlayers addresses every opponent by stable racer index.
    for (unsigned opponent = 0; opponent < racerCount_; ++opponent) {
        if (opponent == racer) continue;
        const unsigned targetPlace = std::clamp(places_[opponent], 1u, racerCount_);
        const unsigned duration = 72 + LightningShrinkTicks[LightningShrinkTicks.size() - racerCount_ + targetPlace - 1];
        switch (ApplyShock(opponent, duration)) {
        case ShockResult::Rejected: break;
        case ShockResult::CancelledMega:
            Log("item-lightning-cancel-mega", opponent, raceMs);
            affected = true;
            break;
        case ShockResult::Shrunk:
            Log("item-lightning-hit", opponent, raceMs);
            affected = true;
            break;
        }
    }
    if (affected) PspGrandPrixItemHit(racer);
    lightningLockUntil_ = frame_ + LightningLockTicks;
    if (sound_) sound_(soundContext_, 276, racer, nullptr); // ObjThunder::ApplyToPlayers, 807B7C20.
    Log("item-lightning-use", racer, raceMs);
}

#if MKW_PSP_BLOOPER_BATCH
bool GrandPrixItems::BlooperTargetModel(unsigned weight, bool rearView, ScePspFVector3 viewForward,
                                        KartItem::Model& model, unsigned& clip) const
{
    using Phase = KartItem::BlooperScreen::Phase;
    const auto phase = blooperScreen_.Current();
    if (phase != Phase::Attack && phase != Phase::AttackEnd) return false;

    // 807A99DC–807A99E8 reads the target driver's weight-specific distance
    // and scale from StaticR 808A5860 and 808A586C.
    constexpr float Distance[]{85.f, 100.f, 140.f};
    constexpr float Scale[]{.39f, .41f, .44f};
    if (weight >= std::size(Distance)) return false;

    const auto& target = *Kinoko::Kart::KartObjectManager::Instance()->object(0);
    constexpr auto up = Vector3f::ey;
    const auto direction = rearView ? Vector3f{-viewForward.x, -viewForward.y, -viewForward.z}
                                    : target.move()->dir() * -1.f;
    auto right = up.cross(direction);
    if (right.squaredLength() <= std::numeric_limits<float>::epsilon()) return false;
    right.normalise();
    const auto back = right.cross(up);
    // GessoScreen::UpdateModel (807A88F8) uses a Y offset of 180
    // and local Z equal to negative distance for an active target.
    const auto position = (target.pos() + up * 180.f - back * Distance[weight]) * WiiToPsp;
    const auto pack = [](const Vector3f& v) { return ScePspFVector3{v.x, v.y, v.z}; };
    model = {6, pack(position), pack(right), pack(up), pack(back), Scale[weight],
             blooperScreen_.AnimationTick(frame_)};
    clip = phase == Phase::Attack ? 1 : 2; // gesso.psp packs start, attack, attack_end.
    return true;
}

void GrandPrixItems::ApplyBlooper(unsigned racer, unsigned raceMs)
{
    std::array<unsigned, PositionCount> racersByPlace;
    racersByPlace.fill(KartItem::NoRacer);
    std::array<KartItem::PowerRacer, PositionCount> field{};
    using Kinoko::Kart::eStatus;
    // 807A972C checks the second and third KartState words. Several of
    // the source bits have no named equivalent in the native status enum.
    constexpr auto Star = static_cast<eStatus>(63);
    constexpr auto NativeInkImmune = static_cast<eStatus>(79);
    constexpr auto SourceActionGate = static_cast<eStatus>(91);
    for (unsigned index = 0; index < racerCount_; ++index) {
        const unsigned place = places_[index];
        if (place >= 1 && place <= racerCount_ && racersByPlace[place - 1] == KartItem::NoRacer)
            racersByPlace[place - 1] = index;
        const auto& player = System::RaceManager::Instance()->player(index);
        const auto& status = Kinoko::Kart::KartObjectManager::Instance()->object(index)->status();
        const bool finished = player.raceTimer().valid;
        field[index] = {finished, finished || status.onBit(eStatus::TriggerRespawn, eStatus::InCannon,
            eStatus::InRespawn, eStatus::AfterRespawn, eStatus::RespawnKillY, Star, NativeInkImmune,
            SourceActionGate)};
    }
    const auto targets = KartItem::BlooperTargets(racer, places_[racer],
        std::span(racersByPlace).first(racerCount_), std::span(field).first(racerCount_));
    if (std::ranges::any_of(std::span(targets).first(racerCount_), [](unsigned splats) { return splats != 0; }))
        PspGrandPrixItemHit(racer);
    for (unsigned target = 0; target < racerCount_; ++target) {
        if (!targets[target]) continue;
        if (target == 0) {
            blooperScreen_.Schedule(frame_, target);
            if (sound_) sound_(soundContext_, 295, target, nullptr); // Player's ink effect, 806A01C8.
        }
        auto& cue = blooperCues_[target];
        cue = {frame_, targets[target], {}};
        // The PSP has one effects viewport. Unauthored emitter seeds come
        // from the same effects stream used by the native pickup emitters.
        if (target == 0) {
            cue.emitterSeeds[0] = ItemPickup::NextEffectSeed(itemEffectsSeed_);
            if (cue.splats >= 2)
                cue.emitterSeeds[1] = ItemPickup::NextEffectSeed(itemEffectsSeed_);
            for (unsigned i = 0; i < std::min<unsigned>(cue.splats, 3); ++i)
                cue.emitterSeeds[i + 2] = ItemPickup::NextEffectSeed(itemEffectsSeed_);
        }
        RaceLog("item-blooper-target owner=%u target=%u splats=%u race_ms=%u\n",
                racer, target, targets[target], raceMs);
    }
}
#endif

#if MKW_PSP_BULLET_BATCH
void GrandPrixItems::OnBulletKartContact(unsigned first, unsigned second)
{
    if (first >= racerCount_ || second >= racerCount_) return;
    using Kinoko::Kart::eStatus;
    auto* manager = Kinoko::Kart::KartObjectManager::Instance();
    auto& a = *manager->object(first);
    auto& b = *manager->object(second);
    const bool firstBullet = a.status().onBit(eStatus::BulletBillItem);
    const bool secondBullet = b.status().onBit(eStatus::BulletBillItem);
    if (firstBullet == secondBullet) return;

    const auto owner = firstBullet ? first : second;
    const auto victim = firstBullet ? second : first;
    if (System::RaceManager::Instance()->player(victim).raceTimer().valid) return;
    auto& hit = firstBullet ? b : a;
    constexpr auto Star = static_cast<eStatus>(63);
    constexpr auto Mega = static_cast<eStatus>(79);
    constexpr auto RejectsItems = static_cast<eStatus>(4 * 32 + 3);
    if (hit.status().onBit(Star, Mega, RejectsItems)) return;

    // StaticR action slot 6 selects the 80569024 launch-on-hit callback.
    if (hit.action()->start(Kinoko::Kart::Action::LaunchSpinLoseItem)) {
        PspGrandPrixItemHit(owner);
        LoseItemFromDamage(victim, owner);
        RaceLog("item-bullet-kart-hit owner=%u target=%u frame=%u\n", owner, victim, frame_);
    }
}

bool GrandPrixItems::UseBullet(Kinoko::Kart::KartObject& kart, unsigned racer, unsigned raceMs)
{
    using Kinoko::Kart::eStatus;
    auto& bullet = bullets_[racer];
    if (!itemRouteLoaded_ || bullet.current != KartItem::BulletRoute::NoPoint ||
        kart.status().onBit(eStatus::TriggerRespawn, eStatus::CannonStart, eStatus::InCannon))
        return false;

    const auto point = racerRoutes_.Sample(racer).point;
    if (!bullet.Start(itemRoute_, point, places_[racer], racerCount_)) return false;
    const auto& up = kart.move()->smoothedUp();
    bullet.modelUp = {up.x, up.y, up.z};

    UpdateBullet(kart, racer, raceMs);
    if (sound_) sound_(soundContext_, 282, racer, nullptr); // Killer::Activate, 8059B7B8.
    RaceLog("item-bullet-use owner=%u point=%u target_place=%u race_ms=%u\n",
            racer, unsigned(bullet.current), bullet.duration.targetPlace, raceMs);
    return true;
}

// Kart::Killer at 8059D97C and 8059DAE4. The uncached sphere test uses the
// authored item point, a 100-unit radius, and the supplied course mask.
static bool ProbeBulletGround(const KartItem::BulletRoute& bullet, const KartItem::RouteData& route,
                              Banana::Vector kartPosition, bool checkSlope)
{
    const auto previous = bullet.previous == KartItem::BulletRoute::NoPoint ?
        route.Links(bullet.current).previous[0] : bullet.previous;
    if (previous >= route.PointCount()) return false;

    const auto current = bullet.Sample(route, false);
    const auto before = route.ReadPoint(previous);
    const auto segment = current.position + before.position * -1.f;
    const auto toCurrent = current.position + kartPosition * -1.f;

    if (checkSlope) {
        Field::CollisionInfo collision{};
        const auto& point = current.position;
        const bool hit = Field::CollisionDirector::Instance()->checkSphereFull(
            100.f, {point.x, point.y, point.z}, Kinoko::EGG::Vector3f::inf,
            Field::KCLTypeMask(0x20e80fff), &collision, nullptr, 0);

        Banana::Vector normal{collision.floorNrm.x, collision.floorNrm.y, collision.floorNrm.z};
        if (!hit || collision.floorDist <= 0.f) {
            // (segment × worldUp) × segment
            normal = {-segment.x * segment.y, segment.x * segment.x + segment.z * segment.z,
                      -segment.z * segment.y};
        }
        if (normal.x * toCurrent.x + normal.y * toCurrent.y + normal.z * toCurrent.z > 0.f)
            return false;
    }

    return KartItem::BulletOutsideRouteRadius(toCurrent, segment, before.radius * 50.f,
                                              current.radius);
}

void GrandPrixItems::UpdateBullet(Kinoko::Kart::KartObject& kart, unsigned racer, unsigned raceMs)
{
    using Kinoko::Kart::eStatus;
    auto& bullet = bullets_[racer];
    if (bullet.current == KartItem::BulletRoute::NoPoint) return;

    const auto& status = kart.status();
    const bool wasEnding = bullet.duration.ending;
    bullet.duration.Tick(places_[racer], status.onBit(eStatus::InCannon),
                         (bullet.flags & KartItem::BulletOnes) != 0);
    if (!wasEnding && bullet.duration.ending)
        RaceLog("item-bullet-exit-start owner=%u race_ms=%u\n", racer, raceMs);
    if (bullet.duration.finished) {
        if (loopSound_) loopSound_(soundContext_, 284, racer, nullptr);
        if (sound_) {
            // Wii cancelBullet (8059C118) starts the brief exit cue.
            const auto& p = kart.pos();
            const Banana::Vector position{p.x, p.y, p.z};
            sound_(soundContext_, 283, racer, &position);
        }
        bullet = {};
        kart.move()->setBulletBillItem(false);
        RaceLog("item-bullet-end owner=%u race_ms=%u\n", racer, raceMs);
        return;
    }

    ++bullet.visualTick;
    // Killer::Init (8059BE8C) smooths the up vector before computing
    // the separate body model matrix. This state advances once per race tick.
    const auto& up = kart.move()->smoothedUp();
    const Banana::Vector kartUp{up.x, up.y, up.z};
    const auto filtered = bullet.modelUp + (kartUp + bullet.modelUp * -1.f) * .1f;
    bullet.modelUp = Banana::NormalizeTrail(filtered, {0.f, 1.f, 0.f});
    const auto& p = kart.pos();
    const auto& d = kart.move()->dir();
    const bool wall = status.onBit(eStatus::WallCollision, eStatus::Wall3Collision);
    const Banana::Vector position{p.x, p.y, p.z};
    if (bullet.CanAdvance(itemRoute_, position, bullet.gravity.liftTarget))
        bullet.Advance(itemRoute_);
    bullet.gravity.Update(bullet.flags, [&](bool checkSlope) {
        return ProbeBulletGround(bullet, itemRoute_, position, checkSlope);
    });
    const auto heading = bullet.Aim(itemRoute_, position, bullet.gravity.liftTarget, wall,
                                    {d.x, d.y, d.z});
    kart.move()->setBulletBillHeading({heading.x, heading.y, heading.z});
    kart.move()->setBulletBillItem(true);
    // Wii KartActor::Update refreshes cue 284 each tick with Bullet status set.
    if (loopSound_) loopSound_(soundContext_, 284, racer, &position);
}
#endif

void GrandPrixItems::UpdateSlot(Kinoko::Kart::KartObject& kart, Slot& slot,
                                unsigned raceMs, unsigned index)
{
    auto& kartItem = Kinoko::Item::ItemDirector::Instance()->kartItem(index);
    auto& inventory = kartItem.inventory();
    const bool respawning = kart.status().onBit(Kinoko::Kart::eStatus::BeforeRespawn,
                                                Kinoko::Kart::eStatus::InRespawn);
    const bool accepted = kartItem.itemPressAccepted() && !respawning &&
            !(attachedAtInput_ & (1u << index)) && !shockDrops_[index].Active();
#if MKW_PSP_BULLET_BATCH
    UpdateBullet(kart, index, raceMs);
    if (accepted && slot.held == BulletBill && UseBullet(kart, index, raceMs)) slot = {};
#endif
#if MKW_PSP_BLUE_SHELL_BATCH
    if (accepted && slot.held == BlueShell && UseBlueShell(kart, index, raceMs)) slot = {};
#endif
    bool holdingThrowable = false;
#if MKW_PSP_THROWABLE_BATCH
    holdingThrowable = throwables_.Tethered(index);
    bool holdingOtherActor = bananas_.Tethered(index);
#if MKW_PSP_SHELL_BATCH
    holdingOtherActor |= shellHolder_.Tethered(index);
#endif
    if (bananaActorsLoaded_ && accepted && !holdingOtherActor && (slot.held == 3 || slot.held == 6)) {
        const unsigned object = AwardObjects[slot.held].object;
        if (throwables_.Attach(object, index, throwableSamples_[index])) {
            RaceLog("item-throwable-attach object=%u racer=%u race_ms=%u\n", object, index, raceMs);
            StoreAttachment(index, slot);
            holdingThrowable = true;
        }
    }
#endif
#if MKW_PSP_SHELL_BATCH
    if (itemRouteLoaded_ && accepted && !holdingThrowable && !bananas_.Tethered(index) && !shellHolder_.Tethered(index)) {
        auto& shell = shellSamples_[index];
        if (slot.held < 2 && shellHolder_.Attach(slot.held, index, shell.frame, shell.stickY)) {
            RaceLog("item-shell-attach object=%u racer=%u race_ms=%u\n", slot.held, index, raceMs);
            StoreAttachment(index, slot);
        } else if (slot.held >= 16 && slot.held <= 17 &&
                   shellHolder_.AttachTriple(AwardObjects[slot.held].object, index, shell.orbit, shell.stickY)) {
            RaceLog("item-triple-shell-attach object=%u racer=%u race_ms=%u\n",
                    unsigned(AwardObjects[slot.held].object), index, raceMs);
            StoreAttachment(index, slot);
        }
    }
#endif
#if MKW_PSP_TRIPLE_BANANA_BATCH
    if (bananaActorsLoaded_ && accepted && !holdingThrowable && slot.held == 18) {
#if MKW_PSP_SHELL_BATCH
        if (!shellHolder_.Tethered(index))
#endif
            if (bananas_.AttachTriple(kart, index, raceMs)) StoreAttachment(index, slot);
    }
#endif
    if (bananaActorsLoaded_ && accepted && !holdingThrowable && slot.held == BananaItem &&
        bananas_.Attach(kart, index, raceMs)) {
        StoreAttachment(index, slot);
    }
#if MKW_PSP_POWER_BATCH
    if (accepted && slot.held == 0x09) {
        if (kart.move()->activateStarItem()) Log("item-star-use", index, raceMs);
        slot = {};
    }
    if (accepted && slot.held == 0x0b) {
        if (kart.move()->activateMegaItem()) {
            if (sound_) sound_(soundContext_, 273, index, nullptr); // Movement::ActivateMega, 80580B14.
            Log("item-mega-use", index, raceMs);
        }
        slot = {};
    }
#endif
#if MKW_PSP_BLOOPER_BATCH
    if (accepted && slot.held == Blooper && blooper_.Start(index)) {
        if (!index) {
            // The owner-view start in 807A81B4 snapshots GessoScreen::UpdateModel.
            // 807A8750 places it above and forward of the kart in the move basis.
            using Kinoko::EGG::Vector3f;
            constexpr auto up = Vector3f::ey;
            auto right = up.cross(kart.move()->dir() * -1.f);
            right.normalise();
            const auto back = right.cross(up);
            const auto position = (kart.pos() + up * 150.f - back * 100.f) * WiiToPsp;
            const auto pack = [](const Vector3f& v) { return ScePspFVector3{v.x, v.y, v.z}; };
            blooperStartModel_ = {6, pack(position), pack(right), pack(up), pack(back), .4f};
        }
        // UseBlooper calls ResetBlooperTimer (807BB9D4), refreshing the
        // slot table's global timer at use, before the delayed application.
        blooperLockUntil_ = frame_ + BlooperLockTicks;
        if (sound_) sound_(soundContext_, 293, index, nullptr); // UseBlooper, 807A81B4.
        Log("item-blooper-use", index, raceMs);
        slot = {};
    }
#endif
    const bool lightningUsed = accepted && slot.held == Lightning;
    if (lightningUsed) {
        UseLightning(index, raceMs);
        slot = {};
    }
    const bool powUsed = accepted && slot.held == PowBlock;
    if (powUsed) {
        pow_.Use(index, std::span(places_).first(racerCount_), frame_);
        powMeritCredited_ = false;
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
            if (!index && sound_) sound_(soundContext_, 227, index, nullptr); // Player::Update, 80798148.
#if MKW_PSP_CLOUD_BATCH
            if (slot.held == ThunderCloud && cloudOwner_ == KartItem::NoRacer) {
                cloudOwner_ = index;
                previousCloudOwner_ = KartItem::NoRacer;
                cloudClock_ = {};
                const auto& point = kart.pos();
                cloudPosition_ = cloudFollow_.Spawn({point.x, point.y, point.z});
                cloudVisualTick_ = 0;
                kart.status().setBit(CloudStatus);
                // ObjKumo::Start sets the object position before playing cue 288.
                if (sound_) sound_(soundContext_, 288, index, &cloudPosition_);
                RaceLog("item-cloud-start racer=%u race_ms=%u\n", index, raceMs);
            }
#endif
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
#if MKW_PSP_BLOOPER_BATCH
            (timer.item == Blooper && frame_ <= blooperLockUntil_) ||
#endif
            (timer.item == PowBlock && pow_.AwardLocked(frame_))) {
            total -= weights[timer.item];
            weights[timer.item] = 0;
        }
    }

    // Player::GetHeldCount includes the award reserved by a normal in-progress roulette.
    std::array<unsigned, ObjectLimits.size()> heldUnits{};
    heldUnits[AwardObjects[BananaItem].object] = bananas_.ActiveCount();
#if MKW_PSP_BLOOPER_BATCH
    if (blooper_.Owner() != KartItem::NoRacer) heldUnits[AwardObjects[Blooper].object] = 1;
#endif
#if MKW_PSP_SHELL_BATCH
    heldUnits[0] = shellHolder_.ActiveCount(0);
    heldUnits[1] = shellHolder_.ActiveCount(1);
#endif
#if MKW_PSP_THROWABLE_BATCH
    for (unsigned object : {KartItem::ThrowableRace::FakeBoxObject, KartItem::ThrowableRace::BombObject})
        heldUnits[object] = throwables_.ActiveCount(object);
#endif
#if MKW_PSP_CLOUD_BATCH
    if (cloudOwner_ != KartItem::NoRacer) heldUnits[AwardObjects[ThunderCloud].object] = 1;
#endif
#if MKW_PSP_BLUE_SHELL_BATCH
    if (blueShellOwner_ != RedShell::NoTarget) heldUnits[AwardObjects[BlueShell].object] = 1;
#endif
#if MKW_PSP_BULLET_BATCH
    for (const auto& bullet : bullets_)
        if (bullet.visualTick) ++heldUnits[AwardObjects[BulletBill].object];
#endif
    const auto countSlot = [&](const Slot& slot, unsigned racer) {
#if MKW_PSP_CLOUD_BATCH
        if (racer == cloudOwner_ && slot.held == ThunderCloud) return;
#endif
        const unsigned item = slot.rolling ? slot.award : slot.held;
        if (item >= AwardObjects.size()) return;
        const auto award = AwardObjects[item];
        const unsigned count = !slot.rolling && HasNativeCharges(item)
            ? Kinoko::Item::ItemDirector::Instance()->kartItem(racer).inventory().currentCount()
            : award.count;
        heldUnits[award.object] += count;
    };
    for (unsigned index = 0; index < racerCount_; ++index) countSlot(slots_[index], index);
    for (unsigned item = 0; item < weights.size(); ++item) {
        const unsigned object = AwardObjects[item].object;
        // One remaining unit admits the award, even when it grants three units.
        if (heldUnits[object] < ObjectLimits[object]) continue;
        total -= weights[item];
        weights[item] = 0;
    }
    auto& rng = System::RaceManager::Instance()->random();
    auto value = rng.getU32(total);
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
    if (slots_[0].rolling) return slots_[0].preview;
    if (slots_[0].held == TripleMushroom) {
        if (mushrooms == 2) return DoubleMushroomIcon;
        if (mushrooms == 1) return Mushroom;
    }
    return slots_[0].held;
}

float GrandPrixItems::Spin() const
{
    return float(frame_ % 180) * (2 * DegreesToRadians);
}

void GrandPrixItems::Log(const char* event, unsigned id, unsigned raceMs)
{
    RaceLog("%s id=%u race_ms=%u\n", event, id, raceMs);
}
