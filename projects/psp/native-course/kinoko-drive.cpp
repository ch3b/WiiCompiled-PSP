#include "kinoko-drive.h"
#include "race-body-rumble.h"
#if MKW_PSP_CONTINUOUS_EXHAUST
#include "race-exhaust-render.h"
#endif
#include "race-log.h"

#include <egg/core/ExpHeap.hh>
#include <egg/core/SceneManager.hh>
#include <egg/util/Stream.hh>
#include <game/item/ItemDirector.hh>
#include <game/item/ItemInventory.hh>
#include <game/kart/KartObjectManager.hh>
#include <game/kart/KartSuspensionPhysics.hh>
#include <game/render/KartCamera.hh>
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

#include <pspkernel.h>

namespace {
namespace EGG = Kinoko::EGG;
namespace Host = Kinoko::Host;
namespace Kart = Kinoko::Kart;
namespace Render = Kinoko::Render;
namespace System = Kinoko::System;
constexpr float WiiToPsp = 0.01f;
// The PSP build cooks compact race and common resources before packaging.
constexpr size_t PhysicsArenaBytes = 8 * 1024 * 1024;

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

bool KinokoDrive::Load(const float*, float, const PspRaceRequest& request, int rivalDriver,
                       unsigned courseId, const char* archive, const char* rivalRoute)
{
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
    static std::unique_ptr<void, decltype(&std::free)> physicsArena{nullptr, std::free};
    if (!physicsArena) physicsArena.reset(std::malloc(PhysicsArenaBytes));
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
        uint32_t seed;
        unsigned courseId;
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
    if (grandPrix_ && rivalDriver >= 0) {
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
    uint32_t seed = grandPrix_ ? std::rotl(sceKernelGetSystemTimeLow(), 24) : 0;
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
    Setup setup{request, ghostSize ? replay : nullptr, hasRival_ ? rivalDriver : -1, seed, courseId};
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
                           System::RaceConfig::Player::Type::Local, setup.selection.drift != 0};
        if (setup.rivalDriver >= 0) {
            race.playerCount = 2;
            race.players[1] = {static_cast<Kinoko::Character>(setup.rivalDriver),
                               Kinoko::Vehicle::Standard_Kart_M,
                               System::RaceConfig::Player::Type::Local, true};
        }
    }, &setup);
    scene_->changeScene(0);
    System::RaceConfig::RegisterInitCallback(nullptr, nullptr);
    Render::KartCamera::Instance()->enableVisualCamera();
    if (!LoadWheelMotion()) {
        loadError_ = "kart-display-data-invalid";
        return false;
    }
    if (grandPrix_ && !courseItems_.Load()) {
        loadError_ = "grand-prix-item-data-invalid";
        return false;
    }
    constexpr size_t ScenarioCapacity = std::tuple_size_v<decltype(System::RaceConfig::Scenario::players)>;
    static_assert(RaceOrder::MaxRacers == ScenarioCapacity);
    racerCount_ = System::RaceConfig::Instance()->raceScenario().playerCount;
    racerOrder_.Reset(racerCount_);
    ReadState();
    if (hasRival_) RaceLog("rival-loaded driver=%d vehicle=1\n", rivalDriver);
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

bool KinokoDrive::RacerModel(unsigned slot, RacerModelIds& ids) const
{
    if (slot >= racerCount_) return false;
    const auto& player = System::RaceConfig::Instance()->raceScenario().players[slot];
    ids = {unsigned(player.character), unsigned(player.vehicle)};
    return true;
}

#if MKW_PSP_CONTINUOUS_EXHAUST
bool KinokoDrive::KartExhaust(unsigned slot, RaceFx::KartExhaustView& view) const
{
    RacerModelIds ids{};
    if (!grandPrix_ || slot >= std::size(drivers_) || !RacerModel(slot, ids) || ids.vehicle >= 18)
        return false;
    const auto& kart = *Kart::KartObjectManager::Instance()->object(slot);
    const auto* race = System::RaceManager::Instance();
    const auto& status = kart.status();
    view.pose = RaceFx::ApplyBodyRumble(kart.pose(), drivers_[slot].bodyRumble);
    view.scale = kart.scale();
    view.speed = kart.velocity().length();
    view.softSpeedLimit = kart.softSpeedLimit();
    view.vehicle = ids.vehicle;
    view.stage = unsigned(race->stage());
    view.countdown = race->getCountdownTimer();
    view.accelerateStart = status.onBit(Kart::eStatus::AccelerateStart);
    view.inAction = status.onBit(Kart::eStatus::InAction);
    return true;
}
#endif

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
    if (hasRival_) {
        SceCtrlData rivalInput{};
        rivalInput.Lx = 128;
        rivalRoute_.Steer(rivalState_, rivalInput);
        System::KPadDirector::Instance()->hostController(1)->setInputsRawStickZeroCenter(
            bool(rivalInput.Buttons & PSP_CTRL_CROSS), Axis(rivalInput.Lx), 0, System::Trick::None);
    }
#if MKW_PSP_RACE_BENCH
    const auto previousItems = mushrooms_;
#endif
    scene_->calc();
    ReadState();
    const auto* karts = Kart::KartObjectManager::Instance();
#if MKW_PSP_RACE_BENCH
    if (grandPrix_ && (input.Buttons & PSP_CTRL_TRIANGLE) && mushrooms_ < previousItems)
        RaceLog("item-use remaining=%u race_ms=%u boost=%u\n", mushrooms_, raceTimeMs_,
                unsigned(karts->object(0)->status().onBit(Kart::eStatus::MushroomBoost)));
#endif
    UpdateKartMotion(*karts->object(0), 0);
    if (hasRival_) UpdateKartMotion(*karts->object(1), 1);
    if (grandPrix_ && state_.stage == 2)
        courseItems_.Step(*karts->object(0), raceTimeMs_, place_);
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
    for (unsigned i = 0; i < (hasRival_ ? 2u : 1u); ++i) {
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
    if (!kart.param()->isBike()) {
        const auto& bsp = kart.param()->bsp();
        driver.bodyRumble = RaceFx::StepBodyRumble(driver.bodyRumblePhase, bsp.rumbleSpeed,
                                                  bsp.rumbleHeight, kart.scale().y);
    }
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
    const auto* race = System::RaceManager::Instance();
    using Stage = System::RaceManager::Stage;
    const auto stage = race->stage();
    state_.stage = unsigned(stage);
    const auto countdown = race->getCountdownTimer();
    if (stage == Stage::Countdown && countdown <= 180) {
        const unsigned elapsed = 180 - countdown;
        banner_ = {1 + elapsed / 60, elapsed % 60};
    } else if (stage == Stage::Race && countdown > -70) {
        banner_ = {4, unsigned(-countdown)};
    } else if (stage == Stage::FinishLocal || stage == Stage::FinishGlobal) {
        banner_ = {5, banner_.id == 5 ? std::min(banner_.frame + 1, 70u) : 0};
    } else {
        banner_ = {};
    }
    state_.checkpoint = race->player().checkpointId();
    const auto milliseconds = [](const System::Timer& timer) {
        return timer.valid ? 60000u * timer.min + 1000u * timer.sec + timer.mil : 0u;
    };
    const bool placeFinalized = state_.finishMs != 0;
    state_.finishMs = milliseconds(race->player().raceTimer());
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
    if (grandPrix_ && !placeFinalized) {
        std::array<double, RaceOrder::MaxRacers> scores{};
        for (unsigned slot = 0; slot < racerCount_; ++slot) {
            const auto& progress = race->player(slot);
            const auto& finish = progress.raceTimer();
            scores[slot] = finish.valid ? RaceOrder::FinishScore(slot, milliseconds(finish))
                                        : progress.raceCompletion();
        }
        racerOrder_.Update(scores);
        const unsigned place = RacerPlace(0);
#if MKW_PSP_RACE_BENCH
        if (place != place_) RaceLog("race-place place=%u race_ms=%u\n", place, raceTimeMs_);
#endif
        place_ = place;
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

static ScePspFMatrix4 DrivePoseToPsp(const EGG::Matrix34f& pose)
{
    return {{pose[0, 0], pose[1, 0], pose[2, 0], 0},
            {pose[0, 1], pose[1, 1], pose[2, 1], 0},
            {pose[0, 2], pose[1, 2], pose[2, 2], 0},
            {pose[0, 3] * WiiToPsp, pose[1, 3] * WiiToPsp, pose[2, 3] * WiiToPsp, 1}};
}

ScePspFMatrix4 KinokoDrive::Model(unsigned player) const
{
    const auto& pose = Kart::KartObjectManager::Instance()->object(player)->pose();
    return DrivePoseToPsp(RaceFx::ApplyBodyRumble(pose, drivers_[player].bodyRumble));
}

ScePspFMatrix4 KinokoDrive::Wheel(unsigned index, unsigned player) const
{
    const auto* kart = Kart::KartObjectManager::Instance()->object(player);
    auto pose = DrivePoseToPsp(kart->pose());
    if (index < kart->param()->tireCount()) {
        const auto wheel = ToPsp(kart->wheelPos(index));
        pose.w = {wheel.x, wheel.y, wheel.z, 1};
    }
    return pose;
}
