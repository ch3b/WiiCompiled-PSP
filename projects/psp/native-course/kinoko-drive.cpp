#include "kinoko-drive.h"

#ifndef MKW_PSP_RACE_BENCH
#define MKW_PSP_RACE_BENCH 0
#endif

#include "CpuGrandPrixRankAssignment.hh"
#include "CpuGrandPrixCourseLength.hh"
#include "CpuGrandPrixSpeed.hh"
#include "CpuDriftApproach.hh"
#include "course-bank.h"
#include "race-log.h"
#include "CpuGrandPrixDecision.hh"
#include "CpuRaceInput.hh"
#include "CpuRouteLane.hh"
#include "CpuSteeringAction.hh"

#include <egg/core/ExpHeap.hh>
#include <egg/core/SceneManager.hh>
#include <egg/util/Stream.hh>
#include <game/item/ItemDirector.hh>
#include <game/item/ItemInventory.hh>
#include <game/kart/KartObjectManager.hh>
#include <game/kart/KartMove.hh>
#include <game/kart/KartDynamics.hh>
#include <game/kart/KartSuspensionPhysics.hh>
#include <game/render/KartCamera.hh>
#include <game/scene/RaceScene.hh>
#include <game/system/CourseMap.hh>
#include <game/system/KPadDirector.hh>
#include <game/system/RaceConfig.hh>
#include <game/system/RaceManager.hh>
#include <game/system/ResourceManager.hh>
#include <host/SceneCreatorDynamic.hh>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <malloc.h>

#include <pspkernel.h>

namespace {

#if MKW_PSP_ITEM_AUDIO
GrandPrixItems* mushroomBoostItems = nullptr;
bool mushroomBoostBeforeItemStep = false;
#endif
PspGrandPrixMerit::RaceInputs* localMerit = nullptr;
#if MKW_PSP_GP_MERIT_HOOKS
PspGrandPrixMerit::CollisionCandidates* localMeritCandidates = nullptr;
PspGrandPrixMerit::ObjectWallEffect* localMeritObjectWall = nullptr;
PspGrandPrixMerit::TrackWallEffect* localMeritTrackWall = nullptr;
#endif
}

extern "C" void PspGrandPrixStartBoost(unsigned slot)
{
    if (slot == 0 && localMerit) localMerit->startBoost = true;
}

extern "C" void PspGrandPrixMiniTurbo(unsigned slot)
{
    if (slot == 0 && localMerit) ++localMerit->miniTurbos;
}

extern "C" void PspGrandPrixOffroad(unsigned slot)
{
    if (slot == 0 && localMerit) ++localMerit->offroad;
}

extern "C" void PspGrandPrixRespawn(unsigned slot)
{
    if (slot == 0 && localMerit) ++localMerit->respawns;
}

extern "C" void PspGrandPrixCollision(unsigned slot)
{
    if (slot == 0 && localMerit) ++localMerit->collisions;
}

#if MKW_PSP_GP_MERIT_HOOKS
extern "C" void PspGrandPrixBodyCandidate()
{
    if (localMeritCandidates) ++localMeritCandidates->bodyMask;
}

extern "C" void PspGrandPrixDamageCandidate(unsigned slot, bool specialWall)
{
    if (slot != 0 || !localMeritCandidates) return;
    auto& candidates = *localMeritCandidates;
    ++(specialWall ? candidates.specialWall : candidates.objectDamage);
}

extern "C" void PspGrandPrixObjectReaction(unsigned slot, unsigned reaction)
{
    if (PspGrandPrixMerit::ObjectDamageCandidate(reaction))
        PspGrandPrixDamageCandidate(slot, false);
}

extern "C" void PspGrandPrixTrackContact(unsigned type, unsigned variant, float movementSpeed,
                                         bool overZipper, bool zipperBoost, int zipperBoostFrames)
{
    if (!localMeritTrackWall) return;
    if (type == 0x0c && variant == 5) {
        ++localMeritCandidates->bush;
        if (localMeritTrackWall->BushContact(movementSpeed, overZipper, zipperBoost,
                                            zipperBoostFrames))
            ++localMerit->effectContacts;
    } else {
        if (PspGrandPrixMerit::TrackWallEffect::RegularContact(type, variant))
            ++localMeritCandidates->trackWall;
        localMeritTrackWall->Contact(type, variant);
    }
}

extern "C" void PspGrandPrixObjectWall(const Kinoko::Kart::KartObject& kart)
{
    if (!localMeritObjectWall || kart.param()->playerIdx() != 0) return;
    ++localMeritCandidates->objectWall;
    localMeritCandidates->objectWallCooldown.Contact(localMerit->frames);
    using Kinoko::Kart::eStatus;
    const auto& status = kart.status();
    if (localMeritObjectWall->Contact(status.onBit(eStatus::OverZipper),
                                    status.onBit(eStatus::ZipperBoost), kart.move()->zipperBoostTimer()))
        ++localMerit->effectContacts;
}
#endif

extern "C" void PspGrandPrixItemHit(unsigned slot)
{
    if (slot == 0 && localMerit) ++localMerit->itemsHit;
}

namespace {
#if MKW_PSP_CLOUD_BATCH || MKW_PSP_BULLET_BATCH || MKW_PSP_POWER_BATCH
GrandPrixItems* kartContactItems = nullptr;
#endif

namespace EGG = Kinoko::EGG;
namespace Host = Kinoko::Host;
namespace Kart = Kinoko::Kart;
namespace Render = Kinoko::Render;
namespace System = Kinoko::System;
constexpr float WiiToPsp = 0.01f;
// The PSP build cooks compact race and common resources before packaging.
#if MKW_PSP_ORDERED_GP
constexpr size_t PhysicsArenaBytes = 6 * 1024 * 1024;
#else
constexpr size_t PhysicsArenaBytes = 8 * 1024 * 1024;
#endif

auto& PhysicsArena()
{
    static std::unique_ptr<void, decltype(&std::free)> arena{nullptr, std::free};
    return arena;
}

// The race scene owns the expanded child heap that consumes the root capacity.
void LogOrderedPhysicsHeadroom(EGG::SceneManager& manager, const char* phase, unsigned tick)
{
    auto* sceneHeap = manager.currentScene()->heap();
    unsigned long live = 0;
    if (sceneHeap->getHeapKind() == EGG::Heap::Kind::Expanded) {
        EGG::ExpHeap::GroupSizeRecord groups;
        static_cast<EGG::ExpHeap*>(sceneHeap)->calcGroupSize(&groups);
        for (Kinoko::u16 group = 0; group < groups.size(); ++group) {
            live += groups.getGroupSize(group);
        }
    }
    RaceLog("ordered-physics-headroom phase=%s tick=%u arena=%lu largest=%lu live=%lu\n",
            phase, tick, static_cast<unsigned long>(PhysicsArenaBytes),
            static_cast<unsigned long>(sceneHeap->getAllocatableSize(32)), live);
}

bool Exists(const char* path)
{
    auto* file = std::fopen(path, "rb");
    if (!file) return false;
    std::fclose(file);
    return true;
}

ScePspFVector3 ToPsp(const EGG::Vector3f& v)
{
    return {v.x * WiiToPsp, v.y * WiiToPsp, v.z * WiiToPsp};
}

int Axis(int value)
{
    const int centered = std::clamp(value - 128, -127, 127);
    if (std::abs(centered) <= 18) return 0;
    return std::clamp((centered * 7 + (centered >= 0 ? 63 : -63)) / 127, -7, 7);
}
}

bool KinokoDrive::PrepareOrderedPhysicsArena(const char* phase, bool allocate)
{
    auto& arena = PhysicsArena();
    const auto before = mallinfo();
    if (allocate && !arena) arena.reset(std::malloc(PhysicsArenaBytes));
    const auto after = mallinfo();
    RaceLog("ordered-arena phase=%s requested=%zu reserved=%u libc_before=%zu,%zu,%zu libc_after=%zu,%zu,%zu\n",
            phase, PhysicsArenaBytes, unsigned(bool(arena)), before.uordblks, before.fordblks,
            before.keepcost, after.uordblks, after.fordblks, after.keepcost);
    return bool(arena);
}

bool KinokoDrive::Load(const float*, float, const PspRaceRequest& request, int rivalDriver,
                       unsigned courseId, const char* archive, const char* rivalRoute,
                       std::span<const PspCourseBank::RacerPair> orderedField, uint32_t lineupSeed,
                       unsigned courseInCup, std::span<const unsigned> cupPoints)
{
    constexpr size_t ScenarioCapacity = std::tuple_size_v<decltype(System::RaceConfig::Scenario::players)>;
    static_assert(RaceOrder::MaxRacers == ScenarioCapacity);
    static_assert(PspCourseBank::MaxRacers == ScenarioCapacity);
    orderedField_ = !orderedField.empty();
    if (orderedField_ && (orderedField.size() > ScenarioCapacity ||
            orderedField.front().driver != request.driver || orderedField.front().vehicle != request.vehicle)) {
        loadError_ = "ordered-field-mismatch";
        return false;
    }
    for (const auto& pair : orderedField) {
        if (pair.driver >= PspKartBank::DriverCount || pair.vehicle >= PspKartBank::VehicleCount ||
                Kinoko::CharacterToWeight(static_cast<Kinoko::Character>(pair.driver)) !=
                Kinoko::VehicleToWeight(static_cast<Kinoko::Vehicle>(pair.vehicle))) {
            loadError_ = "invalid-ordered-field-kart";
            return false;
        }
    }
    if (Kinoko::CharacterToWeight(static_cast<Kinoko::Character>(request.driver)) !=
        Kinoko::VehicleToWeight(static_cast<Kinoko::Vehicle>(request.vehicle))) {
        loadError_ = "incompatible-kart-variant";
        return false;
    }
    if (!Exists("Race/Common.szs") || !Exists(archive)) {
        loadError_ = "physics-assets-missing";
        return false;
    }
    // Keep the contiguous backing block across menu visits. PSP libc can
    // fragment a freed block during a full race and the following menu load.
    auto& physicsArena = PhysicsArena();
    if (!physicsArena) {
        const auto before = mallinfo();
        RaceLog("ordered-memory-before-physics used=%zu free=%zu top=%zu kernel_free=%lu kernel_max=%lu requested=%zu\n",
                before.uordblks, before.fordblks, before.keepcost,
                static_cast<unsigned long>(sceKernelTotalFreeMemSize()),
                static_cast<unsigned long>(sceKernelMaxFreeMemSize()), PhysicsArenaBytes);
        physicsArena.reset(std::malloc(PhysicsArenaBytes));
        const auto after = mallinfo();
        RaceLog("ordered-memory-after-physics obtained=%u used=%zu free=%zu top=%zu\n",
                unsigned(bool(physicsArena)), after.uordblks, after.fordblks, after.keepcost);
    }
    if (!physicsArena) {
        loadError_ = "physics-arena-allocation-failed";
        return false;
    }

    asm volatile("cfc1 %0,$31" : "=r"(originalFcsr_));
    fcsrSaved_ = true;
    const auto fcsr = originalFcsr_ | 0x01000000u;
    asm volatile("ctc1 %0,$31" :: "r"(fcsr));
    heap_ = EGG::ExpHeap::create(physicsArena.get(), PhysicsArenaBytes, Kinoko::DEFAULT_OPT);
    if (!heap_) {
        loadError_ = "physics-heap-initialization-failed";
        return false;
    }
    heap_->setName("PSP physics");
    heap_->becomeCurrentHeap();
    EGG::SceneManager::SetRootHeap(heap_);
    creator_ = EGG::egg_new<Host::SceneCreatorDynamic>();
    scene_ = EGG::egg_new<EGG::SceneManager>(creator_);
    struct Setup {
        const PspRaceRequest& selection;
        const Kinoko::u8* ghost;
        int rivalDriver;
        std::span<const PspCourseBank::RacerPair> orderedField;
        uint32_t seed;
        unsigned courseId;
        unsigned courseInCup;

    };
    Kinoko::u8 replay[sizeof(System::RawGhostFile)]{};
    size_t ghostSize = 0;
    if (auto* file = std::fopen("qa-kinoko-ghost.rkg", "rb")) {
        ghostSize = std::fread(replay, 1, sizeof(replay), file);
        std::fclose(file);
        // The visual QA test drives the fixed kart mesh on this track.
        if (ghostSize < System::RKG_HEADER_SIZE || replay[7] >> 2 != courseId || replay[8] >> 2 >= 18) {
            loadError_ = "invalid-luigi-ghost";
            return false;
        }
    }
    grandPrix_ = ghostSize == 0;
    if (orderedField_ && !grandPrix_) {
        loadError_ = "ordered-field-with-ghost";
        return false;
    }
    if (orderedField_) hasRival_ = orderedField.size() > 1;
    if (grandPrix_ && !orderedField_ && rivalDriver >= 0) {
#if MKW_PSP_RACE_BENCH
        const char* routes[]{courseId == 8 ? "qa-gp-rival" : rivalRoute, rivalRoute};
#else
        const char* routes[]{rivalRoute, courseId == 8 ? "qa-gp-rival" : rivalRoute};
#endif
        for (const auto* path : routes) {
            if (!rivalRoute_.Load(path)) continue;
            hasRival_ = true;
            RaceLog("rival-route file=%s\n", path);
            break;
        }
    }
    // PAL local GP initializes Raceinfo's primary stream from ROTL32(TBL, 24).
    // On PSP use the low word of the local system counter instead of PPC TBL.
    uint32_t seed = orderedField_ ? lineupSeed :
            (grandPrix_ ? std::rotl(sceKernelGetSystemTimeLow(), 24) : 0);
#if MKW_PSP_RACE_BENCH
    if (grandPrix_) {
        if (auto* marker = std::fopen("qa-gp-rng-seed", "rb")) {
            const bool valid = std::fread(&seed, sizeof(seed), 1, marker) == 1 &&
                std::fgetc(marker) == EOF;
            std::fclose(marker);
            if (!valid) {
                loadError_ = "invalid-grand-prix-qa-seed";
                return false;
            }
        }
        RaceLog("race-rng-seed seed=%08lx\n", static_cast<unsigned long>(seed));
    }
#endif
    manualCpuProbe_ = orderedField_ && Exists("qa-manual-slot-one");
    cpuDriftProbeFlags_ = 0;
    Setup setup{request, ghostSize ? replay : nullptr, hasRival_ ? rivalDriver : -1,
            orderedField, seed, courseId, courseInCup};
    System::RaceConfig::RegisterInitCallback([](System::RaceConfig* config, void* data) {
        const auto& setup = *static_cast<const Setup*>(data);
        auto& race = config->raceScenario();
        if (setup.ghost) {
            config->setGhost(setup.ghost);
            race.players[0].type = System::RaceConfig::Player::Type::Ghost;
            return;
        }
        // PAL Kart::Movement selects these ratios before multiplying the
        // stock kart/driver speed. Mirror uses the 150cc speed class.
        constexpr float EngineFactors[] = {0.80f, 0.90f, 1.0f, 1.0f};
        race.mode = System::RaceConfig::Scenario::GameMode::Grand_Prix;
        config->setGrandPrixSeed(setup.seed);
        race.engineSpeedFactor = EngineFactors[std::min(setup.selection.engine, 3u)];
        race.course = static_cast<Kinoko::Course>(setup.courseId);
        race.players[0] = {static_cast<Kinoko::Character>(setup.selection.driver),
                           static_cast<Kinoko::Vehicle>(setup.selection.vehicle),
                           System::RaceConfig::Player::Type::Local, setup.selection.drift == 0};
        if (!setup.orderedField.empty()) {
            race.playerCount = setup.orderedField.size();
            // The first local GP round assigns the last grid position to slot zero.
            race.reverseGrandPrixGrid = setup.courseInCup == 0;
            for (unsigned slot = 1; slot < race.playerCount; ++slot) {
                const auto& pair = setup.orderedField[slot];
                race.players[slot] = {static_cast<Kinoko::Character>(pair.driver),
                                     static_cast<Kinoko::Vehicle>(pair.vehicle),
                                     System::RaceConfig::Player::Type::Cpu, false};
            }
        } else if (setup.rivalDriver >= 0) {
            race.playerCount = 2;
            race.players[1] = {static_cast<Kinoko::Character>(setup.rivalDriver),
                               Kinoko::Vehicle::Standard_Kart_M,
                               System::RaceConfig::Player::Type::Local, true};
        }
    }, &setup);
    scene_->changeScene(0);
    System::RaceConfig::RegisterInitCallback(nullptr, nullptr);
#if MKW_PSP_RACE_BENCH || MKW_PSP_ORDERED_GP
    if (orderedField_ && (MKW_PSP_ORDERED_GP || Exists("qa-ordered-cpu"))) {
        static_cast<Kinoko::Scene::RaceScene*>(scene_->currentScene())->setCpuInputCallback(
                [](void* context) { static_cast<KinokoDrive*>(context)->StepCpuDrivers(); }, this);
    }
#endif
    Render::KartCamera::Instance()->enableVisualCamera();
    racerCount_ = System::RaceConfig::Instance()->raceScenario().playerCount;
    if (!LoadWheelMotion()) {
        loadError_ = "kart-display-data-invalid";
        return false;
    }
    if (grandPrix_ && !courseItems_.Load()) {
        loadError_ = "grand-prix-item-data-invalid";
        return false;
    }
#if MKW_PSP_RACE_BENCH || MKW_PSP_ORDERED_GP
    if (orderedField_ && (MKW_PSP_ORDERED_GP || Exists("qa-ordered-contact"))) {
        auto* karts = Kart::KartObjectManager::Instance();
        karts->setKartContactDisplacementEnabled(true);
        karts->setStandardGrandPrixContactForceEnabled(true);
#if MKW_PSP_RACE_BENCH || MKW_PSP_POWER_BATCH || MKW_PSP_CLOUD_BATCH || MKW_PSP_BULLET_BATCH
        karts->setKartContactEffectSink([](Kinoko::u8 owner, Kinoko::u8 other,
                const Kinoko::EGG::Vector3f&) {
#if MKW_PSP_RACE_BENCH
            RaceLog("ordered-contact owner=%u other=%u\n", unsigned(owner), unsigned(other));
#endif
#if MKW_PSP_POWER_BATCH
            if (kartContactItems) {
                kartContactItems->OnStarKartContact(owner, other);
#if MKW_PSP_GP_MERIT_HOOKS
                kartContactItems->OnMegaKartContact(owner, other);
#endif
            }
#endif
#if MKW_PSP_CLOUD_BATCH
            if (kartContactItems) kartContactItems->OnCloudKartContact(owner, other);
#endif
#if MKW_PSP_BULLET_BATCH
            if (kartContactItems) kartContactItems->OnBulletKartContact(owner, other);
#endif
        });
#endif
    }
#endif
    racerOrder_.Reset(racerCount_);
    // PAL DriftSelect enables the controller flag on button 1 (Manual).
    merit_.driftTypeFlag = request.drift == 1;
#if MKW_PSP_GP_MERIT_HOOKS
    meritSources_ |= PspGrandPrixMerit::Boosts | PspGrandPrixMerit::Offroad;
    // PAL 8058F5B4/805944C0 set the deferred-respawn flag only for player type 4.
    // Offline GP uses local slot 0 (PAL type 0) and counts at 805799AC instead.
    if (grandPrix_) meritSources_ |= PspGrandPrixMerit::Respawns;
#if MKW_PSP_BULLET_BATCH && MKW_PSP_BLUE_SHELL_BATCH && MKW_PSP_SHELL_BATCH && \
    MKW_PSP_POWER_BATCH && MKW_PSP_THROWABLE_BATCH && MKW_PSP_BLOOPER_BATCH && MKW_PSP_CLOUD_BATCH
    // Local GP has the physical, area, kart-contact and timed Cloud credits.
    if (grandPrix_) meritSources_ |= PspGrandPrixMerit::ItemHits;
#endif
#endif
    observeRace_ = Exists("qa-gp-observe");
    resultTimes_.fill(0);
#if MKW_PSP_RACE_BENCH || MKW_PSP_ORDERED_GP
    if (orderedField_) {
        const auto *map = System::CourseMap::Instance();
        const unsigned checkpointCount = map->getCheckPointCount();
        unsigned finish = checkpointCount;
        for (unsigned id = 0; id < checkpointCount; ++id) {
            if (map->getCheckPoint(id)->isFinishLine()) finish = id;
        }
        struct CheckpointLinks {
            std::array<System::CpuCourseCheckpointLink, System::MapdataCheckPath::MAX_NEIGHBORS> values;
            unsigned count;
            [[nodiscard]] bool empty() const { return count == 0; }
            [[nodiscard]] unsigned size() const { return count; }
            auto begin() const { return values.begin(); }
            auto end() const { return values.begin() + count; }
        };
        const auto readLinks = [map](unsigned id) {
            const auto *point = map->getCheckPoint(id);
            CheckpointLinks links{};
            links.count = point->nextCount();
            for (unsigned i = 0; i < links.count; ++i) {
                links.values[i] = {point->nextPoint(i)->id(), point->nextDistance(i)};
            }
            return links;
        };
        const auto length = System::CpuGrandPrixCourseLength(finish, checkpointCount, readLinks);
        cpuCourseLength_ = length.value_or(0.0f);
        RaceLog("ordered-course-length checkpoints=%u finish=%u valid=%u length=%.9f\n",
                checkpointCount, finish, unsigned(length.has_value()), cpuCourseLength_);
    }
#endif
#if MKW_PSP_RACE_BENCH || MKW_PSP_ORDERED_GP
    const auto cpuTuning = CpuTuningSelection::GrandPrix(request.engine);
    if (orderedField_) {
        const bool opening = System::CpuGpSelectByRacePosition(courseInCup);
        std::array<System::CpuTargetRankCandidate, ScenarioCapacity - 1> candidates{};
        for (unsigned slot = 1; slot < racerCount_; ++slot) {
            candidates[slot - 1] = {slot, 0, false,
                unsigned(System::RaceConfig::Instance()->raceScenario().startGridIndex(slot)) + 1,
                slot < cupPoints.size() ? cupPoints[slot] : 0};
        }
        auto& raceRandom = System::RaceManager::Instance()->random();
        const auto beforeRankDraws = raceRandom.state();
        const auto ranks = System::AssignOrdinaryCpuTargetRanks(
                std::span(candidates).first(racerCount_ - 1), racerCount_, 1,
                opening, false, raceRandom);
        for (unsigned slot = 1; slot < racerCount_; ++slot) {
            RaceLog("ordered-target-rank round=%u slot=%u grid=%u points=%u target=%d\n",
                    courseInCup + 1, slot, candidates[slot - 1].racePlayerValue,
                    candidates[slot - 1].scenarioScore, ranks[slot - 1]);
        }
        if ((MKW_PSP_ORDERED_GP || Exists("qa-ordered-speed-cap")) && cpuCourseLength_ > 0.0f) {
            size_t size = 0;
            const auto *data = System::ResourceManager::Instance()->getFile(
                    "kartAISpdParam.bin", &size, System::ArchiveId::Core);
            cpuSpeedEngine_ = cpuTuning.engineGroup;
            // The cooked Common archive retains the supplied Wii member byte-for-byte.
            cpuSpeedDiagnostic_ = data && CpuTuningSource::ReadSpeed(
                    {static_cast<const std::uint8_t *>(data), size}, cpuTuning.speedSeries, courseId,
                    cpuTuning.speedColumn,
                    cpuSpeedPreset_);
            if (cpuSpeedDiagnostic_) {
                for (unsigned slot = 1; slot < racerCount_; ++slot) {
                    cpuTargetRanks_[slot] = ranks[slot - 1];
                    cpuSpeed_[slot] = System::InitialCpuGrandPrixSpeedController(
                            cpuTuning.engineGroup, cpuTuning.ActionSet());
                }
                RaceLog("ordered-speed-preset course=%u engine=%u base=%.9f scale=%.9f cap=%.9f series=%u column=%u\n",
                        courseId, cpuTuning.engineGroup, cpuSpeedPreset_[0], cpuSpeedPreset_[1],
                        cpuSpeedPreset_[2], cpuTuning.speedSeries, cpuTuning.speedColumn);
            }
        }
        RaceLog("ordered-rank-rng before=%016llx after=%016llx\n",
                static_cast<unsigned long long>(beforeRankDraws),
                static_cast<unsigned long long>(raceRandom.state()));
    }
#else
    (void)courseInCup;
    (void)cupPoints;
#endif
#if MKW_PSP_RACE_BENCH || MKW_PSP_ORDERED_GP
    if (orderedField_ && (MKW_PSP_ORDERED_GP || Exists("qa-ordered-drift-approach"))) {
        size_t size = 0;
        const auto *data = System::ResourceManager::Instance()->getFile(
                "kartAIActionParam.bin", &size, System::ArchiveId::Core);
        cpuActionsDiagnostic_ = data && CpuTuningSource::ReadActions(
                {static_cast<const std::uint8_t *>(data), size}, cpuTuning.ActionSet(), cpuActions_);
        RaceLog("ordered-drift-approach table=%u available=%u\n",
                cpuTuning.ActionSet(), unsigned(cpuActionsDiagnostic_));
    }
#endif
    ReadState();
    if (orderedField_) {
        LogOrderedPhysicsHeadroom(*scene_, "loaded", 0);
        const auto* pads = System::KPadDirector::Instance();
        const auto* progress = System::RaceManager::Instance();
        for (unsigned slot = 0; slot < racerCount_; ++slot) {
            RacerModelIds ids{};
            if (!RacerModel(slot, ids)) return false;
            const auto model = Model(slot);
            RaceLog("ordered-slot slot=%u driver=%u vehicle=%u x=%.4f y=%.4f z=%.4f pad=%d\n",
                    slot, ids.driver, ids.vehicle, model.w.x, model.w.y, model.w.z,
                    progress->player(slot).inputs() == &pads->playerInput(slot));
            const auto& flags = Kart::KartObjectManager::Instance()->object(slot)->status();
            RaceLog("ordered-role slot=%u cpu=%u strategy_auto=%u pad_auto=%u\n", slot,
                    unsigned(flags.onBit(Kart::eStatus::CpuRacer)),
                    unsigned(flags.onBit(Kart::eStatus::CpuAutomaticSteering)),
                    unsigned(flags.onBit(Kart::eStatus::AutoDrift)));
        }
    } else if (hasRival_) {
        RaceLog("rival-loaded driver=%d vehicle=1\n", rivalDriver);
    }
#if MKW_PSP_RACE_BENCH
    if (Exists("qa-kart-stat-trace")) {
        for (unsigned i = 0; i < RacerCount(); ++i) {
            RacerModelIds ids{};
            if (!RacerModel(i, ids)) break;
            const auto& stats = Kart::KartObjectManager::Instance()->object(i)->param()->stats();
            using StatWords = std::array<uint32_t, 99>;
            const auto words = std::bit_cast<StatWords>(stats);
            for (unsigned j = 0; j < words.size(); ++j) {
                RaceLog("kart-stat sample=%u vehicle=%u driver=%u byte_offset=%u word_hex=%08lx\n",
                        i, ids.vehicle, ids.driver, 4 * j, static_cast<unsigned long>(words[j]));
            }
        }
    }
#endif
    return true;
}

ScePspFVector3 KinokoDrive::Position(unsigned slot) const
{
    return ToPsp(Kart::KartObjectManager::Instance()->object(slot)->pos());
}

std::optional<PspGrandPrixMerit::MeritRange>
KinokoDrive::CompletedMerit(unsigned course, unsigned engine) const
{
    // PAL 80743180 loads the class cadence from 808CB3CC. Only 50cc
    // disables this positive term, so higher classes need the original producer.
    if (!state_.finishMs || engine != 0) return {};
    PspGrandPrixMerit::PenaltyLimits limits;
#if MKW_PSP_GP_MERIT_HOOKS
    limits = PspGrandPrixMerit::MushroomCollisionLimits(course, merit_, meritCandidates_);
#endif
    return PspGrandPrixMerit::RaceMeritRange(
        merit_, PspGrandPrixMerit::ReferenceFrames(course, engine), meritSources_, limits);
}

unsigned KinokoDrive::RacerFinishMs(unsigned slot) const
{
    if (slot >= racerCount_) return 0;
    if (resultTimes_[0]) return resultTimes_[slot];
    const auto& timer = System::RaceManager::Instance()->player(slot).raceTimer();
    return timer.valid ? 60000u * timer.min + 1000u * timer.sec + timer.mil : 0u;
}

void* KinokoDrive::AllocateResultAtlas(size_t bytes)
{
    return scene_->currentScene()->heap()->alloc(static_cast<Kinoko::u32>(bytes), 64);
}

void* KinokoDrive::AllocateRaceArt(size_t bytes, size_t retained)
{
    auto* heap = scene_->currentScene()->heap();
    if (heap->getHeapKind() != EGG::Heap::Kind::Frame ||
        heap->getAllocatableSize(64) < bytes + retained) return nullptr;
    return heap->alloc(static_cast<Kinoko::u32>(bytes), 64);
}

namespace Kinoko::Kart {
void PspMushroomBoost(const KartMove* move, const EGG::Vector3f& position)
{
#if MKW_PSP_ITEM_AUDIO
    if (!mushroomBoostItems) return;
    const auto* objects = KartObjectManager::Instance();
    const auto& race = System::RaceConfig::Instance()->raceScenario();
    for (unsigned slot = 0; slot < race.playerCount; ++slot) {
        if (objects->object(slot)->move() == move) {
            const bool playDashSound = race.players[slot].type != System::RaceConfig::Player::Type::Ghost;
            mushroomBoostItems->OnMushroomBoost(slot, {position.x, position.y, position.z},
                                                mushroomBoostBeforeItemStep, playDashSound);
            return;
        }
    }
#else
    (void)move;
    (void)position;
#endif
}
} // namespace Kinoko::Kart

bool KinokoDrive::RacerModel(unsigned slot, RacerModelIds& ids) const
{
    if (slot >= racerCount_) return false;
    const auto& player = System::RaceConfig::Instance()->raceScenario().players[slot];
    ids = {unsigned(player.character), unsigned(player.vehicle)};
    return true;
}

KinokoDrive::~KinokoDrive()
{
    if (scene_) {
        while (scene_->currentScene()) scene_->destroyCurrentSceneNoIncoming(true);
        EGG::egg_delete(scene_);
        EGG::egg_delete(creator_);
    }
    if (heap_) {
        EGG::SceneManager::SetRootHeap(nullptr);
        heap_->destroy();
    }
    if (fcsrSaved_) asm volatile("ctc1 %0,$31" :: "r"(originalFcsr_));
}

#if MKW_PSP_RACE_BENCH || MKW_PSP_ORDERED_GP
namespace {
void StepOrderedCpu(unsigned stage, unsigned raceMs, unsigned count, const RaceOrder& raceOrder,
        const CpuTuningSource::Actions* actions)
{
    struct Opponent {
        System::CpuGrandPrixRouteStrategy strategy{};
        System::CpuRouteProgress route{};
        System::CpuDriveActionState action{};
        float outsideDriftRadians = 0.0f;
        System::CpuDriftApproach approach;
    };
    static std::array<Opponent, 12> opponents;
    static System::CpuEnemyGraph graph;
    static const void* courseData = nullptr;
    static unsigned ticks = 0;
    constexpr EGG::Vector3f up{0, 1, 0};
    constexpr System::CpuGrandPrixRouteTuning tuning{};
    if (stage == 0) {
        courseData = nullptr;
        ticks = 0;
    }
    if (stage != 2) return;
    const bool initializing = courseData == nullptr;
    if (initializing) {
        size_t size = 0;
        const auto* data = System::ResourceManager::Instance()->getFile(
                "course.kmp", &size, System::ArchiveId::Course);
        if (!data || size < 16) return;
        courseData = data;
    }
    const System::MapdataFileAccessor accessor(static_cast<const System::MapdataFileAccessor::SData*>(courseData));
    const System::MapdataEnemyRouteProbe points(accessor);
    const auto readPoint = [&](Kinoko::u8 id) { return points.point(id); };
    auto& rng = System::RaceManager::Instance()->random();
    if (initializing && (!graph.load(points) || graph.next(0).empty())) {
        courseData = nullptr;
        return;
    }
    for (unsigned slot = 1; slot < count; ++slot) {
        auto& [strategy, route, action, outsideDriftRadians, approach] = opponents[slot];
        const auto separateLane = [&](Kinoko::u8 point, float lateral, float width) {
            std::array<System::CpuRouteLaneRacer, 11> racers{};
            for (unsigned i = 1; i < count; ++i) {
                const auto& other = opponents[i];
                racers[i - 1] = i == slot ? System::CpuRouteLaneRacer{i, point, lateral, false} :
                        System::CpuRouteLaneRacer{i, other.strategy.history.current,
                                other.route.lateral, other.route.updating};
            }
            return System::CpuSeparateRouteLane(slot, point, lateral, width,
                    std::span{racers.data(), count - 1});
        };
        if (initializing) {
            opponents[slot] = {};
            strategy.hasLaneOccupancy = true;
            // Wii 80730510 and 8073CCA8 use the zero-based starting grid
            // column, STGI pole direction, and half of the first ENPT width.
            const auto* stageInfo = System::CourseMap::Instance()->getStageInfo();
            const unsigned pole = stageInfo ? stageInfo->polePosition() : 1;
            const auto grid = System::RaceConfig::Instance()->raceScenario().startGridIndex(slot);
            const int column = int(grid % 3) - 1;
            const float halfWidth = 0.5f * tuning.widthMultiplier * readPoint(0).radius;
            const float initialLateral = float(pole == 1 ? -column : column) * halfWidth;
            RaceLog("ordered-grid-route slot=%u column=%d pole=%u half=%.6f lateral=%.6f\n",
                    slot, column, pole, halfWidth, initialLateral);
            System::InitializeCpuGrandPrixRoute(strategy, route, 0, initialLateral, false, graph,
                    tuning, up, rng, readPoint, separateLane);
            route.mode = route.activeMode = route.defaultMode = 2;
            route.nearDistance = route.nextNearDistance = 1000.0f;
            // 80730510 passes REL float 808A2670 to 8073B5DC for subsequent turns.
            route.turnBias = -0.3f;
        }
        auto* kart = Kart::KartObjectManager::Instance()->object(slot);
        if (!kart->status().onBit(Kart::eStatus::CpuRacer)) continue;
        auto* move = kart->move();
        const auto& scenario = System::RaceConfig::Instance()->raceScenario();
        const auto approachGate = [&](bool enabled) {
            if (!actions) return true;
            const auto place = raceOrder.Place(slot);
            const auto threshold = CpuTuningSource::DriftApproachThreshold(*actions, place);
            const auto before = rng.state();
            const bool accepted = approach.update(enabled, threshold, false, rng);
            if (MKW_PSP_RACE_BENCH && before != rng.state()) {
                RaceLog("ordered-drift-draw slot=%u race_ms=%u place=%u threshold=%u accepted=%u "
                        "before=%016llx after=%016llx\n", slot, raceMs, place, unsigned(threshold),
                        unsigned(accepted), static_cast<unsigned long long>(before),
                        static_cast<unsigned long long>(rng.state()));
            }
            return accepted;
        };
        const auto decision = System::BuildCpuGrandPrixDecision(strategy, route, graph, tuning, kart->pos(),
                up, action.phase == System::CpuDriveActionState::Phase::Driving, kart->speed(),
                scenario.engineSpeedFactor * kart->param()->stats().speed,
                rng, readPoint, separateLane, approachGate);
        System::CpuRaceFrame frame;
        const bool automatic = kart->status().onBit(Kart::eStatus::CpuAutomaticSteering);
        const bool driving = action.phase == System::CpuDriveActionState::Phase::Driving;
        const auto heading = automatic || !driving ? move->vel1Dir() :
                kart->mainRot().rotateVector(EGG::Vector3f::ez);
        auto roadNormal = move->smoothedUp();
        if (roadNormal.squaredLength() <= std::numeric_limits<float>::epsilon()) {
            roadNormal = EGG::Vector3f::ey;
        }
        const auto targetOffset = decision.target - kart->pos();
        const auto steer = [&](const auto& state) {
            if (automatic) {
                frame.steering = System::CpuSteeringFromTarget(heading, targetOffset, roadNormal, 3.0f);
            } else {
                move->setCpuLeanInput(System::ReadCpuManualDriveSteering(state).movementLean);
            }
        };
        const auto driveStatus = System::ReadCpuDriveStatus(kart->status());
        if (MKW_PSP_RACE_BENCH && ticks % 60 == 0) {
            RaceLog("ordered-body-permission slot=%u ms=%u allowed=%u burnout=%u\n",
                    slot, raceMs, unsigned(driveStatus.steeringStatus61),
                    unsigned(kart->status().onBit(Kart::eStatus::Burnout)));
        }
        const auto driftSteer = [&](auto& state) {
            if (automatic) {
                steer(state);
                return;
            }
            const auto input = System::UpdateCpuManualDriftSteering(state,
                    kart->status().onBit(Kart::eStatus::TouchingGround), driveStatus.hop);
            frame.steering = input.horizontal;
            if (MKW_PSP_RACE_BENCH && ticks % 15 == 0) {
                RaceLog("ordered-manual-drift slot=%u ms=%u stick=%.6f auxiliary=%.6f\n",
                        slot, raceMs, input.horizontal, input.auxiliary);
            }
        };
        const auto steerFlags = System::UpdateCpuDriveAction(action, frame.buttons, automatic,
                decision.checks, driveStatus, steer, driftSteer);
        const float driftYaw = System::UpdateCpuOutsideDriftBodyYaw(outsideDriftRadians,
                move->outsideDriftAngle(), driveStatus.manualDrift);
        if (driftYaw != 0.0f) {
            kart->dynamics()->setMainRot(System::ApplyCpuBodyYaw(kart->mainRot(), roadNormal, driftYaw));
            if (MKW_PSP_RACE_BENCH && ticks % 15 == 0) {
                RaceLog("ordered-drift-body-yaw slot=%u ms=%u radians=%.9f\n", slot, raceMs, driftYaw);
            }
        }
        if (steerFlags.kartStatus61) {
            auto forward = heading;
            forward.normalise2();
            const float weight = steerFlags.primary ? decision.headingWeight : decision.steeringWeight;
            const auto desired = System::CpuBlendedSteeringTarget(forward, targetOffset, roadNormal, weight);
            if (desired.squaredLength() > std::numeric_limits<float>::epsilon()) {
                EGG::Quatf correction;
                correction.makeVectorRotation(forward, desired);
                auto body = correction * kart->mainRot();
                body.normalise();
                kart->dynamics()->setMainRot(body);
                if (MKW_PSP_RACE_BENCH && driving && ticks % 60 == 0) {
                    RaceLog("ordered-manual-body slot=%u ms=%u weight=%.9f delta_w=%.9f raw=%u\n",
                            slot, raceMs, weight, correction.w,
                            unsigned(System::CpuRawHorizontalStick(frame.steering)));
                }
            }
        }
        auto* pad = System::KPadDirector::Instance()->hostController(slot);
        const bool accepted = pad && System::SubmitCpuRaceInput(*pad, frame);
        if (MKW_PSP_RACE_BENCH && kart->isBike() && ticks % 60 == 0) {
            RaceLog("ordered-bike-lean slot=%u ms=%u auto=%u phase=%u steer=%.6f lean=%.6f\n",
                    slot, raceMs, unsigned(automatic), unsigned(action.phase),
                    frame.steering, move->bikeLeanInput());
        }
        if (MKW_PSP_RACE_BENCH && ticks % 30 == 0)
            RaceLog("ordered-cpu slot=%u ms=%u point=%u speed=%.4f raw=%u buttons=%u accepted=%u\n",
                    slot, raceMs, unsigned(route.target.currentPoint), kart->speed(),
                    unsigned(System::CpuRawHorizontalStick(frame.steering)), unsigned(frame.buttons), unsigned(accepted));
        if (MKW_PSP_RACE_BENCH && ticks % 60 == 0) {
            const auto &progress = System::RaceManager::Instance()->player(slot);
            const auto &status = kart->status();
            const auto &pos = kart->pos();
            const auto &target = decision.target;
            const unsigned flags = unsigned(status.onBit(Kart::eStatus::TouchingGround)) |
                    (unsigned(status.onBit(Kart::eStatus::WallCollision)) << 1) |
                    (unsigned(status.onBit(Kart::eStatus::BeforeRespawn)) << 2) |
                    (unsigned(status.onBit(Kart::eStatus::InRespawn)) << 3) |
                    (unsigned(progress.drivingWrongWay()) << 4);
            RaceLog("ordered-route-state slot=%u ms=%u point=%u checkpoint=%u flags=%u "
                    "x=%.2f y=%.2f z=%.2f target_x=%.2f target_y=%.2f target_z=%.2f "
                    "distance=%.3f near=%.3f mode=%u stick=%.5f speed=%.5f\n", slot, raceMs,
                    unsigned(route.target.currentPoint), unsigned(progress.checkpointId()), flags,
                    pos.x, pos.y, pos.z, target.x, target.y, target.z, route.distance,
                    route.nearDistance, route.activeMode, frame.steering, kart->speed());
        }
    }
    ++ticks;
}
}
#endif

namespace {
std::array<double, RaceOrder::MaxRacers> CurrentRaceScores(
        const System::RaceManager& race, unsigned count)
{
    std::array<double, RaceOrder::MaxRacers> scores{};
    for (unsigned slot = 0; slot < count; ++slot) {
        const auto& progress = race.player(slot);
        const auto& finish = progress.raceTimer();
        scores[slot] = finish.valid ? RaceOrder::FinishScore(slot, finish.min, finish.sec, finish.mil)
                                    : progress.raceCompletion();
    }
    return scores;
}
}

#if MKW_PSP_RACE_BENCH || MKW_PSP_ORDERED_GP
void KinokoDrive::StepCpuDrivers() {
    const auto* race = System::RaceManager::Instance();
    const auto stage = race->stage();
    const auto& timer = race->timerManager();
    unsigned raceMs = 0;
    if (timer.frameCounter() != 0) {
        const auto now = timer.currentTimer();
        if (now.valid) raceMs = now.min * 60000u + now.sec * 1000u + now.mil;
    }
    auto order = racerOrder_;
    order.Update(CurrentRaceScores(*race, racerCount_));
    if (cpuSpeedDiagnostic_ && stage == System::RaceManager::Stage::Race) {
        auto *karts = Kart::KartObjectManager::Instance();
        std::array<System::CpuGrandPrixProgress, RaceOrder::MaxRacers - 1> progress{};
        std::array<unsigned, RaceOrder::MaxRacers - 1> cpuSlots{};
        unsigned count = 0;
        for (auto slot : order.Slots()) {
            if (slot == 0) continue;
            cpuSlots[count] = slot;
            progress[count++].distance = System::CpuGrandPrixDistance(
                    race->player(slot).raceCompletion(), cpuCourseLength_);
        }
        System::UpdateCpuGrandPrixLeaderGaps(std::span(progress).first(count));
        // 80742944 applies a shared offset when the trailing human leads
        // the first CPU by more than 6400 Wii distance units.
        constexpr float LeadOffsetByEngine[] = {8.0f, 10.0f, 12.0f};
        const float humanDistance = System::CpuGrandPrixDistance(
                race->player(0).raceCompletion(), cpuCourseLength_);
        const float humanLead = humanDistance - progress.front().distance;
        const float leadOffset = std::clamp((humanLead - 6400.0f) / 6400.0f, 0.0f, 1.0f) *
                LeadOffsetByEngine[cpuSpeedEngine_];
        // This opening-course probe holds source initialization for the
        // rank blend and comparison offset until their updates are bound.
        constexpr float CourseStartRankBlend = 0.0f;
        for (unsigned i = 0; i < count; ++i) {
            const auto slot = cpuSlots[i];
            auto *kart = karts->object(slot);
            const auto phase = race->player(slot).highestLap();
            const bool driftAuto = kart->status().onBit(Kart::eStatus::DriftAuto);
            cpuSpeed_[slot].immediateOffset += leadOffset;
            const auto cap = System::UpdateCpuGrandPrixSpeed(cpuSpeed_[slot], {
                    cpuSpeedPreset_[0], cpuSpeedPreset_[1], cpuSpeedPreset_[2],
                    static_cast<unsigned>(cpuTargetRanks_[slot]), CourseStartRankBlend,
                    progress[i].gapToLeader, i + 1, phase, driftAuto});
            kart->move()->setCpuSpeedCap(cap);
            if (MKW_PSP_RACE_BENCH && orderedPhysicsTick_ % 120 == 0) {
                RaceLog("ordered-speed-cap tick=%u slot=%u cpu_position=%u rank=%u gap=%.9f "
                        "highest_lap=%u drift=%u cap=%.9f grounded=%u jump=%u offset=%.9f\n",
                        orderedPhysicsTick_, slot, i + 1, unsigned(cpuTargetRanks_[slot]),
                        progress[i].gapToLeader, phase, unsigned(driftAuto), cap,
                        unsigned(kart->status().onBit(Kart::eStatus::TouchingGround)),
                        unsigned(kart->status().onBit(Kart::eStatus::JumpPad)), leadOffset);
            }
        }
    }
    StepOrderedCpu(unsigned(stage), raceMs, racerCount_, order,
            cpuActionsDiagnostic_ ? &cpuActions_ : nullptr);
}
#endif

void KinokoDrive::Step(const SceCtrlData& input)
{
    const bool accelerate = input.Buttons & PSP_CTRL_CROSS;
    const bool brake = input.Buttons & PSP_CTRL_SQUARE;
    const bool r = input.Buttons & PSP_CTRL_RTRIGGER;
    // Square brakes. The separate R trigger supplies the original hop/drift flag,
    // including when Cross is released, without commanding a brake.
    const unsigned buttons = unsigned(accelerate) | (unsigned(brake) << 1) |
        (unsigned(bool(input.Buttons & PSP_CTRL_TRIANGLE)) << 2) | (unsigned(r) << 3);
    int steer = Axis(input.Lx);
    if (input.Buttons & PSP_CTRL_LEFT) steer = -7;
    if (input.Buttons & PSP_CTRL_RIGHT) steer = 7;
    state_.stickX = input.Lx;
    state_.steerLeftSteps += steer < 0;
    state_.steerRightSteps += steer > 0;
    auto trick = System::Trick::None;
    if (input.Buttons & PSP_CTRL_UP) trick = System::Trick::Up;
    else if (input.Buttons & PSP_CTRL_DOWN) trick = System::Trick::Down;
    if (auto* controller = System::KPadDirector::Instance()->hostController())
        controller->setInputsRawStickZeroCenter(buttons, steer, -Axis(input.Ly), trick);
    if (hasRival_ && !orderedField_) {
        SceCtrlData rivalInput{};
        rivalInput.Lx = 128;
        rivalRoute_.Steer(rivalState_, rivalInput);
        System::KPadDirector::Instance()->hostController(1)->setInputsRawStickZeroCenter(
            bool(rivalInput.Buttons & PSP_CTRL_CROSS), Axis(rivalInput.Lx), 0, System::Trick::None);
    }
#if MKW_PSP_RACE_BENCH
    const auto previousItems = mushrooms_;
#endif
#if MKW_PSP_CLOUD_BATCH || MKW_PSP_BULLET_BATCH || MKW_PSP_POWER_BATCH
    kartContactItems = grandPrix_ && state_.stage == 2 ? &courseItems_ : nullptr;
#endif
    // PAL RaceinfoPlayer::Update counts from the first race-instance update
    // through the finishing update, with the place from before the update.
    const bool meritPending = grandPrix_ && state_.finishMs == 0;
    if (meritPending) {
        ++merit_.frames;
        merit_.leadingFrames += place_ == 1;
        localMerit = &merit_;
#if MKW_PSP_GP_MERIT_HOOKS
        localMeritCandidates = &meritCandidates_;
        localMeritObjectWall = &meritObjectWall_;
        localMeritTrackWall = &meritTrackWall_;
#endif
    }
#if MKW_PSP_ITEM_AUDIO
    mushroomBoostItems = grandPrix_ && state_.stage == 2 ? &courseItems_ : nullptr;
    mushroomBoostBeforeItemStep = true;
#endif
    if (grandPrix_ && state_.stage == 2) courseItems_.PrepareItemInput();
    scene_->calc();
#if MKW_PSP_ITEM_AUDIO
    mushroomBoostItems = nullptr;
#endif
#if MKW_PSP_CLOUD_BATCH || MKW_PSP_BULLET_BATCH || MKW_PSP_POWER_BATCH
    kartContactItems = nullptr;
#endif
#if MKW_PSP_RACE_BENCH
    if (manualCpuProbe_) {
        const auto& status = Kart::KartObjectManager::Instance()->object(1)->status();
        const auto& pad = System::KPadDirector::Instance()->playerInput(1);
        const bool current = pad.currentState().drift();
        const bool previous = pad.lastState().drift();
        const unsigned flags = unsigned(status.onBit(Kart::eStatus::DriftInput)) |
                (unsigned(status.onBit(Kart::eStatus::HopStart)) << 1) |
                (unsigned(status.onBit(Kart::eStatus::Hop)) << 2) |
                (unsigned(status.onBit(Kart::eStatus::DriftManual)) << 3) |
                (unsigned(status.onBit(Kart::eStatus::TouchingGround)) << 4);
        if (current != previous || ((flags ^ cpuDriftProbeFlags_) & 0x0f) != 0) {
            RaceLog("ordered-drift-physics slot=1 tick=%u ms=%u pad=%u last_pad=%u flags=%02x\n",
                    orderedPhysicsTick_, raceTimeMs_, unsigned(current), unsigned(previous), flags);
        }
        cpuDriftProbeFlags_ = flags;
    }
    if (orderedField_ && state_.stage < 2 &&
            System::RaceManager::Instance()->stage() == System::RaceManager::Stage::Race) {
        const auto* pads = System::KPadDirector::Instance();
        for (unsigned slot = 1; slot < racerCount_; ++slot) {
            const auto& input = pads->playerInput(slot);
            RaceLog("ordered-first-cpu-packet slot=%u previous=%u current=%u\n",
                    slot, unsigned(input.lastState().accelerate()), unsigned(input.currentState().accelerate()));
        }
    }
#endif
    if (orderedField_ && ++orderedPhysicsTick_ % 120 == 0 && MKW_PSP_RACE_BENCH) {
        LogOrderedPhysicsHeadroom(*scene_, "running", orderedPhysicsTick_);
    }
    ReadState();
#if MKW_PSP_GP_MERIT_HOOKS
    localMeritCandidates = nullptr;
    localMeritObjectWall = nullptr;
    localMeritTrackWall = nullptr;
#endif
    if (state_.finishMs) localMerit = nullptr;
    if (observeRace_ && ++observeTick_ % 8 == 0 && state_.stage == 2) {
        RaceLog("ordered-local tick=%u race_ms=%u lap=%u checkpoint=%u x=%.4f z=%.4f "
                "heading=%.6f speed=%.4f buttons=%08lx steering=%d\n",
                observeTick_, raceTimeMs_, Lap(), state_.checkpoint, state_.position.x,
                state_.position.z, state_.heading, state_.speed,
                static_cast<unsigned long>(input.Buttons), steer);
    }
#if MKW_PSP_RACE_BENCH
    if (orderedField_ && state_.stage == 2 && orderedPhysicsTick_ % 8 == 0) {
        RaceLog("ordered-local tick=%u race_ms=%u lap=%u checkpoint=%u x=%.4f z=%.4f "
                "heading=%.6f speed=%.4f buttons=%08lx steering=%d\n",
                orderedPhysicsTick_, raceTimeMs_, Lap(), state_.checkpoint, state_.position.x,
                state_.position.z, state_.heading, state_.speed,
                static_cast<unsigned long>(input.Buttons), steer);
    }
#endif
    const auto* karts = Kart::KartObjectManager::Instance();
#if MKW_PSP_GP_MERIT_HOOKS
    if (meritPending && !state_.finishMs) {
        const auto& player = *karts->object(0);
        using Kart::eStatus;
        const auto& status = player.status();
        const float speed = player.velocity().length();
        const bool beforeRespawn = status.onBit(eStatus::BeforeRespawn);
        const bool bullet = status.onBit(eStatus::BulletBillItem);
        const bool overZipper = status.onBit(eStatus::OverZipper);
        meritObjectWall_.Update(speed, beforeRespawn, overZipper, bullet);
        if (meritTrackWall_.Update(speed, beforeRespawn, overZipper,
                                  status.onBit(eStatus::ZipperBoost), player.move()->zipperBoostTimer(),
                                  bullet))
            ++merit_.effectContacts;
    }
#endif
#if MKW_PSP_RACE_BENCH
    if (grandPrix_ && (input.Buttons & PSP_CTRL_TRIANGLE) && mushrooms_ < previousItems)
        RaceLog("item-use remaining=%u race_ms=%u boost=%u\n", mushrooms_, raceTimeMs_,
                unsigned(karts->object(0)->status().onBit(Kart::eStatus::MushroomBoost)));
#endif
    UpdateKartMotion(*karts->object(0), 0);
    if (hasRival_ || orderedField_) UpdateKartMotion(*karts->object(1), 1);
    if (grandPrix_ && state_.stage == 2) {
        std::array<unsigned, 12> itemPlaces{};
        for (unsigned slot = 0; slot < racerCount_; ++slot)
            itemPlaces[slot] = RacerPlace(slot);
#if MKW_PSP_ITEM_AUDIO
        mushroomBoostItems = &courseItems_;
        mushroomBoostBeforeItemStep = false;
#endif
        courseItems_.Step(*karts->object(0), raceTimeMs_, place_, std::span(itemPlaces).first(racerCount_));
#if MKW_PSP_ITEM_AUDIO
        mushroomBoostItems = nullptr;
#endif
    }
    localMerit = nullptr;
    if (meritPending && state_.finishMs) {
        RaceLog("gp-merit-timing frames=%u leading_frames=%u finish_ms=%u "
                "start_boost=%u mini_turbos=%u offroad=%u item_hits=%u effect_contacts=%u "
                "respawns=%u collisions=%u wheel=%u drift=%u sources=%02x\n",
                unsigned(merit_.frames), unsigned(merit_.leadingFrames), unsigned(state_.finishMs),
                unsigned(merit_.startBoost), unsigned(merit_.miniTurbos), unsigned(merit_.offroad),
                unsigned(merit_.itemsHit), unsigned(merit_.effectContacts), unsigned(merit_.respawns),
                unsigned(merit_.collisions), unsigned(merit_.wheelController),
                unsigned(merit_.driftTypeFlag), meritSources_);
    }
}

#if MKW_PSP_RACE_BENCH
int KinokoDrive::CountdownRemaining() const
{
    return System::RaceManager::Instance()->getCountdownTimer();
}

void KinokoDrive::LogLaunchFrame(int preStepCountdown, bool throttle) const
{
    const auto* kart = Kart::KartObjectManager::Instance()->object(0);
    const auto& status = kart->status();
    const auto& pose = kart->pose();
    RaceLog("launch-frame remaining=%d throttle=%u charge=%.6f boost=%u burnout=%u speed=%.4f pitch=%.6f "
            "wheel_speed=%.6f wheel_front=%.6f wheel_rear=%.6f rival_front=%.6f "
            "stick_x=%u manual_drift=%u front_yaw_deg=%.3f\n",
            preStepCountdown, unsigned(throttle), kart->state()->startBoostCharge(),
            unsigned(status.onBit(Kart::eStatus::Boost)), unsigned(status.onBit(Kart::eStatus::Burnout)),
            state_.speed, std::atan2(pose[1, 2], std::hypot(pose[0, 2], pose[2, 2])),
            wheels_[0].speed, wheels_[0].spin[0], wheels_[0].spin[2], wheels_[1].spin[0],
            state_.stickX, unsigned(status.onBit(Kart::eStatus::DriftManual)), wheels_[0].steerDegrees);
}
#endif

bool KinokoDrive::LoadWheelMotion()
{
    const auto& scenario = System::RaceConfig::Instance()->raceScenario();
    for (unsigned i = 0; i < racerCount_; ++i) {
        const unsigned vehicle = unsigned(scenario.players[i].vehicle);
        const bool bike = vehicle >= 18;
        const unsigned recordBytes = bike ? 176 : 336; // PAL GetBike/KartPartsDispEntry.
        size_t size = 0;
        const auto* file = System::ResourceManager::Instance()->getFile(
            bike ? "bikePartsDispParam.bin" : "kartPartsDispParam.bin", &size, System::ArchiveId::Core);
        if (!file || size < 4) return false;
        EGG::RamStream stream(file, size);
        stream.setEndian(std::endian::big);
        const auto count = stream.read_u32();
        const auto index = vehicle - (bike ? 18 : 0);
        if ((size - 4) % recordBytes != 0 || (size - 4) / recordBytes != count || index >= count)
            return false;
        stream.jump(4 + index * recordBytes + 4);
        auto& wheels = wheels_[i];
        wheels.maxSpeed = stream.read_f32();
        wheels.minSpeed = stream.read_f32();
        if (!std::isfinite(wheels.minSpeed) || !std::isfinite(wheels.maxSpeed) ||
            wheels.minSpeed > wheels.maxSpeed) return false;
    }
    return true;
}

void KinokoDrive::UpdateKartMotion(const Kart::KartObject& kart, unsigned player)
{
    using Kart::eStatus;
    const auto& status = kart.status();
    auto& wheels = wheels_[player];
    // PAL Movement::Update (80586E90) filters a display speed independently of physics.
    float blend = 0.3f;
    if (state_.stage < 2) {
        if (status.onBit(eStatus::ChargeStartBoost)) {
            wheels.target = 10.f * kart.state()->startBoostCharge();
        } else {
            wheels.target = 0.f;
            blend = 0.7f;
        }
    } else if (status.onBit(eStatus::Burnout, eStatus::ChargingSSMT)) {
        wheels.target = 10.f;
    } else {
        wheels.target = kart.speed();
        if (std::abs(wheels.target) < 5.f && status.onBit(eStatus::TouchingGround) &&
            status.onBit(eStatus::Accelerate, eStatus::Brake) && status.offBit(eStatus::InAction) &&
            status.onBit(eStatus::WallCollision, eStatus::Wall3Collision))
            wheels.target = status.onBit(eStatus::Accelerate) ? -5.f : 5.f;
    }
    wheels.speed += blend * (wheels.target - wheels.speed);
    const float speed = std::clamp(wheels.speed, wheels.minSpeed, wheels.maxSpeed);
    // PAL Wheel and WheelFront (8059AC70, 8059AECC) retain phase and wrap once.
    constexpr float Tau = 6.283185307179586f;
    const unsigned count = std::min<unsigned>(kart.param()->tireCount(), 4);
    for (unsigned i = 0; i < count; ++i) {
        const float radius = kart.tirePhysics(i)->effectiveRadius();
        if (radius > 0.f) wheels.spin[i] += speed / radius;
        if (wheels.spin[i] > Tau) wheels.spin[i] -= Tau;
        else if (wheels.spin[i] < -Tau) wheels.spin[i] += Tau;
    }

    // PAL DriverController (807CB198) reads the hop side in both drift modes.
    const auto* move = kart.move();
    const int side = move->hopStickX();
    auto& driver = drivers_[player];
    if (status.onBit(eStatus::DriftManual, eStatus::DriftAuto) && side) {
        if (side != driver.driftSide) driver.driftTicks = 0;
        driver.driftSide = side;
        driver.driftTicks = std::min(driver.driftTicks + 1, 29);
    } else {
        driver.driftTicks = std::max(driver.driftTicks - 2, 0);
    }

    // PAL DriverController (807CD32C), ordinary local kart path.
    // The extra analog term is disabled in this race mode. Drift flags
    // supply the local yaw offset independently of kart physics steering.
    if (status.onBit(eStatus::Burnout, eStatus::BeforeRespawn, eStatus::InRespawn, eStatus::InCannon))
        return;
    const bool drifting = status.onBit(eStatus::DriftManual, eStatus::DriftAuto) ||
        move->getAppliedHopStickX() != 0;
    const bool standstillSteer = status.onBit(eStatus::ChargingSSMT) &&
        status.onBit(eStatus::StickLeft, eStatus::StickRight);
    const bool left = side == 1 || (side != -1 && status.onBit(eStatus::StickLeft));
    const float target = drifting || standstillSteer ? (left ? 5.0f : -5.0f) : 0.0f;
    const float step = drifting ? 3.0f : 2.0f;
    wheels.steerDegrees += std::clamp(target - wheels.steerDegrees, -step, step);
}

unsigned KinokoDrive::FrontWheelCount(unsigned player) const
{
    const auto* kart = Kart::KartObjectManager::Instance()->object(player);
    using Body = Kart::KartParam::Stats::Body;
    return kart->param()->stats().body == Body::Four_Wheel_Kart ? 2 : 1;
}

float KinokoDrive::FrontSteer(unsigned player) const
{
    return wheels_[player].steerDegrees * 0.01745329238474369f;
}

void KinokoDrive::ReadState()
{
    const auto* kart = Kart::KartObjectManager::Instance()->object(0);
    state_.position = ToPsp(kart->pos());
    const auto& status = kart->status();
    const bool respawning = status.onBit(Kart::eStatus::BeforeRespawn, Kart::eStatus::InRespawn);
    state_.respawns += respawning && !wasRespawning_;
    wasRespawning_ = respawning;
    state_.walls += status.onBit(Kart::eStatus::WallCollisionStart);
    mushrooms_ = std::clamp(Kinoko::Item::ItemDirector::Instance()->itemInventory(0).currentCount(), 0, 3);
    const auto& pose = kart->pose();
    state_.heading = std::atan2(pose[0, 2], pose[2, 2]);
    state_.speed = kart->speed() * 60 * WiiToPsp;
    state_.driftCharge = kart->move()->mtCharge();
    state_.gripSpeedFactor = kart->move()->kclSpeedFactor();
    state_.hops += status.onBit(Kart::eStatus::HopStart) && status.onBit(Kart::eStatus::Hop);
    state_.hopHeight = std::max(state_.hopHeight, kart->move()->hopPosY() * WiiToPsp);
    const bool drifting = kart->move()->driftState() != Kart::KartMove::DriftState::NotDrifting;
    state_.driftSteps += drifting;
    auto* race = System::RaceManager::Instance();
    using Stage = System::RaceManager::Stage;
    const auto stage = race->stage();
    state_.stage = unsigned(stage);
    const auto countdown = race->getCountdownTimer();
    if (stage == Stage::Countdown && countdown <= 180) {
        const unsigned elapsed = 180 - countdown;
        banner_ = {1 + elapsed / 60, elapsed % 60};
    } else if (stage == Stage::Race && countdown > -70) {
        banner_ = {4, unsigned(-countdown)};
    } else if (resultTimes_[0] || stage == Stage::FinishLocal || stage == Stage::FinishGlobal) {
        banner_ = {5, banner_.id == 5 ? std::min(banner_.frame + 1, 70u) : 0};
    } else {
        banner_ = {};
    }
    state_.checkpoint = race->player().checkpointId();
    const auto actorForward = kart->mainRot().rotateVector(EGG::Vector3f::ez);
    const auto& velocityForward = kart->move()->vel1Dir();
    lakitu_ = {race->player().drivingWrongWay(), status.onBit(Kart::eStatus::InAction),
               status.onBit(Kart::eStatus::BeforeRespawn), status.onBit(Kart::eStatus::InRespawn),
               {actorForward.x, actorForward.y, actorForward.z},
               {velocityForward.x, velocityForward.y, velocityForward.z}};
    const auto milliseconds = [](const System::Timer& timer) {
        return timer.valid ? 60000u * timer.min + 1000u * timer.sec + timer.mil : 0u;
    };
    const bool placeFinalized = state_.finishMs != 0;
    state_.finishMs = resultTimes_[0] ? resultTimes_[0] : milliseconds(race->player().raceTimer());
    raceTimeMs_ = state_.finishMs;
    const auto& timer = race->timerManager();
    // currentTimer() reads the preceding frame. At zero its unsigned
    // subtraction wraps and the subsequent float conversion traps on PSP.
    if (raceTimeMs_ == 0 && timer.frameCounter() != 0)
        raceTimeMs_ = milliseconds(timer.currentTimer());
    if (hasRival_) {
        const auto& rival = *Kart::KartObjectManager::Instance()->object(1);
        const auto& rivalPose = rival.pose();
        rivalState_.stage = state_.stage;
        rivalState_.position = ToPsp(rival.pos());
        rivalState_.heading = std::atan2(rivalPose[0, 2], rivalPose[2, 2]);
        rivalState_.speed = rival.speed() * 60 * WiiToPsp;
        const auto& rivalProgress = race->player(1);
        const unsigned rivalFinishMs = milliseconds(rivalProgress.raceTimer());
#if MKW_PSP_RACE_BENCH
        if (rivalFinishMs && !rivalState_.finishMs)
            RaceLog("rival-finish race_ms=%u\n", rivalFinishMs);
#endif
        rivalState_.finishMs = rivalFinishMs;
        rivalState_.checkpoint = rivalProgress.checkpointId();
        const bool respawning = rival.status().onBit(Kart::eStatus::BeforeRespawn, Kart::eStatus::InRespawn);
        rivalState_.respawns += respawning && !rivalRespawning_;
        rivalRespawning_ = respawning;
        if (raceTimeMs_ >= nextRivalLogMs_) {
            RaceLog("rival-sample race_ms=%u x=%.2f y=%.2f z=%.2f speed=%.2f respawns=%u\n",
                    raceTimeMs_, rivalState_.position.x, rivalState_.position.y, rivalState_.position.z,
                    rivalState_.speed, rivalState_.respawns);
            nextRivalLogMs_ = raceTimeMs_ + 5000;
        }
    }
    for (unsigned slot = 2; slot < racerCount_; ++slot) {
        UpdateKartMotion(*Kart::KartObjectManager::Instance()->object(slot), slot);
    }
    if (grandPrix_ && !placeFinalized) {
        const auto scores = CurrentRaceScores(*race, racerCount_);
        racerOrder_.Update(scores);
#if MKW_PSP_RACE_BENCH || MKW_PSP_ORDERED_GP
        if (MKW_PSP_RACE_BENCH && orderedField_ && orderedPhysicsTick_ % 120 == 0) {
            if (cpuCourseLength_ > 0.0f) {
                std::array<System::CpuGrandPrixProgress, RaceOrder::MaxRacers - 1> progress{};
                std::array<unsigned, RaceOrder::MaxRacers - 1> cpuSlots{};
                unsigned count = 0;
                for (auto slot : racerOrder_.Slots()) {
                    if (slot == 0) continue;
                    cpuSlots[count] = slot;
                    progress[count++].distance = System::CpuGrandPrixDistance(
                            race->player(slot).raceCompletion(), cpuCourseLength_);
                }
                System::UpdateCpuGrandPrixLeaderGaps(std::span(progress).first(count));
                for (unsigned i = 0; i < count; ++i) {
                    const auto slot = cpuSlots[i];
                    RaceLog("ordered-cpu-gap tick=%u slot=%u place=%u completion=%.9f "
                            "distance=%.9f gap=%.9f\n", orderedPhysicsTick_, slot, RacerPlace(slot),
                            race->player(slot).raceCompletion(), progress[i].distance,
                            progress[i].gapToLeader);
                }
            }
            for (auto slot : racerOrder_.Slots()) {
                const auto& finish = race->player(slot).raceTimer();
                RaceLog("ordered-position tick=%u stage=%u slot=%u place=%u score=%.9f finished=%u finish_ms=%u\n",
                        orderedPhysicsTick_, unsigned(stage), unsigned(slot), RacerPlace(slot),
                        scores[slot], unsigned(finish.valid), milliseconds(finish));
            }
        }
#endif
        const unsigned place = RacerPlace(0);
#if MKW_PSP_RACE_BENCH || MKW_PSP_ORDERED_GP
        if (place != place_) RaceLog("race-place place=%u race_ms=%u\n", place, raceTimeMs_);
#endif
        place_ = place;
        if (racerCount_ > 1 && raceTimeMs_) {
            auto times = std::span(resultTimes_).first(racerCount_);
            std::array<float, RaceOrder::MaxRacers> completion{};
            for (unsigned slot = 0; slot < racerCount_; ++slot) {
                const auto& player = race->player(slot);
                times[slot] = milliseconds(player.raceTimer());
                completion[slot] = player.raceCompletion();
            }
            const unsigned clock = timer.frameCounter() ? milliseconds(timer.currentTimer()) : raceTimeMs_;
            constexpr unsigned GrandPrixLaps = 3; // Matches the native lap-finish rule.
            if (RaceOrder::CompleteGrandPrix(times, std::span(completion).first(racerCount_),
                    GrandPrixLaps, clock, race->random())) {
                state_.finishMs = times.front();
                raceTimeMs_ = state_.finishMs;
                if (banner_.id != 5) banner_ = {5, 0};
                for (unsigned slot = 0; slot < racerCount_; ++slot) {
                    RaceLog("gp-finish slot=%u place=%u finish_ms=%u assigned=%u\n",
                            slot, RacerPlace(slot), times[slot],
                            unsigned(!race->player(slot).raceTimer().valid));
                }
            }
        }
    }
    lap_ = std::clamp(int(race->player().raceCompletion()), 1, 3);
}

unsigned KinokoDrive::DriverFrame(unsigned player) const
{
    const auto& driver = drivers_[player];
    if (!driver.driftTicks) return 1;
    const unsigned phase = driver.driftTicks <= 10 ? 0 : driver.driftTicks <= 22 ? 1 : 2;
    return (driver.driftSide > 0 ? 2 : 5) + phase;
}

KinokoView KinokoDrive::View(bool rear) const
{
    const auto* camera = Render::KartCamera::Instance();
    const auto* kart = Kart::KartObjectManager::Instance()->object(0);
    const auto& params = kart->param()->camera();
    auto target = camera->target(rear);
    // The simulation camera tracks the kart's ground point. The Wii view
    // lifts its rendered look-at using the kartCameraParam.bin target height.
    target.y += params.targetPosY;
    return {ToPsp(camera->eye(rear)), ToPsp(target), params.fov};
}

ScePspFMatrix4 KinokoDrive::Model(unsigned player) const
{
    const auto& pose = Kart::KartObjectManager::Instance()->object(player)->pose();
    return {{pose[0, 0], pose[1, 0], pose[2, 0], 0},
            {pose[0, 1], pose[1, 1], pose[2, 1], 0},
            {pose[0, 2], pose[1, 2], pose[2, 2], 0},
            {pose[0, 3] * WiiToPsp, pose[1, 3] * WiiToPsp, pose[2, 3] * WiiToPsp, 1}};
}

ScePspFVector3 KinokoDrive::ModelScale(unsigned player) const
{
    const auto& scale = Kart::KartObjectManager::Instance()->object(player)->scale();
    return {scale.x, scale.y, scale.z};
}

#if MKW_PSP_BULLET_BATCH
ScePspFMatrix4 KinokoDrive::BulletModel(unsigned player) const
{
    const auto* kart = Kart::KartObjectManager::Instance()->object(player);
    auto model = Model(player);
    const auto up = courseItems_.BulletModelUp(player);
    // 8059BE8C uses the full physics rotation but offsets the model
    // origin by the difference from the vehicle BSP's initial height.
    const float offset = (150.f - kart->bsp().initialYPos) * WiiToPsp;
    model.w.x += up.x * offset;
    model.w.y += up.y * offset;
    model.w.z += up.z * offset;
    return model;
}
#endif

ScePspFMatrix4 KinokoDrive::Wheel(unsigned index, unsigned player) const
{
    const auto* kart = Kart::KartObjectManager::Instance()->object(player);
    auto pose = Model(player);
    if (index < kart->param()->tireCount()) {
        const auto wheel = ToPsp(kart->wheelPos(index));
        pose.w = {wheel.x, wheel.y, wheel.z, 1};
    }
    return pose;
}
