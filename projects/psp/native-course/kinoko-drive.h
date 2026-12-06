#pragma once

#ifndef MKW_PSP_ORDERED_GP
#define MKW_PSP_ORDERED_GP 0
#endif

#include "CpuGrandPrixSpeed.hh"
#include "CpuTuningSource.hh"

#include "driving.h"

#include <span>
#include "grand-prix-items.h"
#include "grand-prix-merit.h"
#include "race-bench-route.h"
#include "race-order.h"

namespace PspCourseBank {
struct RacerPair;
}

namespace Kinoko::EGG {
class ExpHeap;
class SceneManager;
}
namespace Kinoko::Host {
class SceneCreatorDynamic;
}

namespace Kinoko::Kart {
class KartObject;
}

struct KinokoView {
    ScePspFVector3 eye{}, target{};
    float fov = 55;
};

struct RaceBanner {
    unsigned id = 0, frame = 0; // 1 through 5 are the localized race cues.
};

struct KinokoLakituState {
    bool wrongWay = false, inAction = false, beforeRespawn = false, inRespawn = false;
    ScePspFVector3 kartForward{}, movementForward{};
};

class KinokoDrive {
public:
    KinokoDrive() = default;
    KinokoDrive(const KinokoDrive&) = delete;
    KinokoDrive& operator=(const KinokoDrive&) = delete;
    ~KinokoDrive();

    struct RacerModelIds {
        unsigned driver, vehicle;
    };
    static bool PrepareOrderedPhysicsArena(const char* phase, bool allocate);
    bool Load(const float* origin, float heading, const PspRaceRequest& request, int rivalDriver,
              unsigned courseId, const char* archive, const char* rivalRoute,
              std::span<const PspCourseBank::RacerPair> orderedField = {}, uint32_t lineupSeed = 0,
              unsigned courseInCup = 0, std::span<const unsigned> cupPoints = {});
    void Step(const SceCtrlData& input);
    const DriveState& State() const { return state_; }
    KinokoView View(bool rear = false) const;
    ScePspFMatrix4 Model(unsigned player = 0) const;
    ScePspFVector3 ModelScale(unsigned player) const;
#if MKW_PSP_BULLET_BATCH
    ScePspFMatrix4 BulletModel(unsigned player) const;
#endif
    ScePspFMatrix4 Wheel(unsigned index, unsigned player = 0) const;
    float WheelSpin(unsigned index, unsigned player) const { return wheels_[player].spin[index]; }
    unsigned RaceTimeMs() const { return raceTimeMs_; }
    unsigned DriverFrame(unsigned player = 0) const;
    const char* LoadError() const { return loadError_; }
    const GrandPrixItems& CourseItems() const { return courseItems_; }
    bool GrandPrix() const { return grandPrix_; }
    unsigned Items() const { return mushrooms_; }
    RaceBanner Banner() const { return banner_; }
    const KinokoLakituState& LakituState() const { return lakitu_; }
    unsigned Lap() const { return lap_; }
    float FrontSteer(unsigned player) const;
    unsigned FrontWheelCount(unsigned player) const;
    bool HasRival() const { return hasRival_; }
    unsigned RacerCount() const { return racerCount_; }
    bool RacerModel(unsigned slot, RacerModelIds& ids) const;
    unsigned RacerPlace(unsigned slot) const { return racerOrder_.Place(slot); }
    ScePspFVector3 Position(unsigned slot) const;
    unsigned RacerFinishMs(unsigned slot) const;
    std::optional<PspGrandPrixMerit::MeritRange> CompletedMerit(unsigned course, unsigned engine) const;
    unsigned MeritSources() const { return meritSources_; }
    void* AllocateResultAtlas(size_t bytes);
    void* AllocateRaceArt(size_t bytes, size_t retained);
    const DriveState& RivalState() const { return rivalState_; }
    unsigned Place() const { return place_; }
#if MKW_PSP_RACE_BENCH
    int CountdownRemaining() const;
    void LogLaunchFrame(int preStepCountdown, bool throttle) const;
#endif

private:
    struct WheelMotion {
        float minSpeed = 0, maxSpeed = 0;
        float target = 0, speed = 0, steerDegrees = 0;
        float spin[4]{};
    };
    struct DriverMotion {
        int driftSide = 0, driftTicks = 0;
    };
    bool LoadWheelMotion();
    void UpdateKartMotion(const Kinoko::Kart::KartObject& kart, unsigned player);
    void ReadState();
#if MKW_PSP_RACE_BENCH || MKW_PSP_ORDERED_GP
    void StepCpuDrivers();
#endif
    const char* loadError_ = "physics-load-failed";
    Kinoko::EGG::ExpHeap* heap_ = nullptr;
    Kinoko::Host::SceneCreatorDynamic* creator_ = nullptr;
    Kinoko::EGG::SceneManager* scene_ = nullptr;
    DriveState state_{};
    DriveState rivalState_{};
    RaceBenchRoute rivalRoute_;
    RaceOrder racerOrder_;
    std::array<unsigned, RaceOrder::MaxRacers> resultTimes_{};
    float cpuCourseLength_ = 0.0f;
    std::array<Kinoko::System::CpuGrandPrixSpeedController, RaceOrder::MaxRacers> cpuSpeed_{};
    std::array<int, RaceOrder::MaxRacers> cpuTargetRanks_{};
    CpuTuningSource::Speed cpuSpeedPreset_{};
    unsigned cpuSpeedEngine_ = 0;
    bool cpuSpeedDiagnostic_ = false;
    CpuTuningSource::Actions cpuActions_{};
    bool cpuActionsDiagnostic_ = false;
    bool manualCpuProbe_ = false;
    unsigned cpuDriftProbeFlags_ = 0;
    GrandPrixItems courseItems_;
    RaceBanner banner_{};
    KinokoLakituState lakitu_{};
    WheelMotion wheels_[RaceOrder::MaxRacers]{};
    DriverMotion drivers_[RaceOrder::MaxRacers]{};
    unsigned raceTimeMs_ = 0, lap_ = 1, mushrooms_ = 0;
    unsigned place_ = 1, racerCount_ = 0;
    bool grandPrix_ = false;
    bool hasRival_ = false, orderedField_ = false;
    bool rivalRespawning_ = false;
    unsigned nextRivalLogMs_ = 0;
    unsigned orderedPhysicsTick_ = 0;
    unsigned observeTick_ = 0;
    PspGrandPrixMerit::RaceInputs merit_{};
#if MKW_PSP_GP_MERIT_HOOKS
    PspGrandPrixMerit::CollisionCandidates meritCandidates_{};
    PspGrandPrixMerit::ObjectWallEffect meritObjectWall_;
    PspGrandPrixMerit::TrackWallEffect meritTrackWall_;
#endif
    unsigned meritSources_ = PspGrandPrixMerit::Timing | PspGrandPrixMerit::Controller;
    bool observeRace_ = false;
    bool wasRespawning_ = false, fcsrSaved_ = false;
    uint32_t originalFcsr_ = 0;
};
