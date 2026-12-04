#pragma once

#include "item-box-index.h"

#include "pow-sequence.h"
#include "item-lightning-visual-state.h"
#if MKW_PSP_PICKUP_FX
#include "item-lightning-bolt.h"
#include "item-lightning-playback.h"
#include "item-pickup-playback.h"
#endif
#include "item-actors/banana-race.h"
#include "item-actors/item-respawn-route.h"
#include "item-actors/racer-item-route.h"
#if MKW_PSP_CLOUD_BATCH || MKW_PSP_BLOOPER_BATCH
#include "item-actors/race-power-items.h"
#endif
#if MKW_PSP_CLOUD_BATCH
#include "item-actors/cloud-follow.h"
#endif
#if MKW_PSP_SHELL_BATCH
#include "item-actors/shell-race.h"
#endif
#if MKW_PSP_BULLET_BATCH
#include "item-actors/bullet-route.h"
#endif
#if MKW_PSP_BLUE_SHELL_BATCH
#include "item-actors/blue-shell-route.h"
#endif
#if MKW_PSP_THROWABLE_BATCH
#include "item-actors/throwable-race.h"
#endif

#include <psptypes.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace Kinoko::System { class MapdataAreaBase; }
namespace Kinoko::EGG { struct Vector3f; }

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

struct GrandPrixBlooperCue {
    unsigned frame = 0;
    uint8_t splats = 0;
    std::array<uint16_t, 5> emitterSeeds{};
};

class GrandPrixItems {
public:
    static constexpr unsigned MaxBoxes = ItemBoxVisual::BoxIndex::Capacity;
    static constexpr unsigned Empty = 0x14;
    static constexpr unsigned DoubleMushroomIcon = 19;

    using BoxSoundCallback = void (*)(void*, unsigned box, unsigned racer, const Banana::Vector&);

    void BindSound(void* context, Banana::RaceActors::SoundCallback callback,
                   Banana::RaceActors::SoundCallback loopCallback = nullptr,
                   BoxSoundCallback boxCallback = nullptr)
    {
        soundContext_ = context;
        sound_ = callback;
        loopSound_ = loopCallback;
        boxSound_ = boxCallback;
        bananas_.BindSound(context, callback);
    }

    bool Load();
    void Step(Kinoko::Kart::KartObject& kart, unsigned raceMs, unsigned position = 1,
              std::span<const unsigned> fieldPlaces = {});
    std::span<const GrandPrixItemBox> Boxes() const { return {boxes_.data(), boxCount_}; }
    // Indexed like Boxes(); tick zero means the box has not broken in this race.
    std::span<const GrandPrixItemBoxBreak> BoxBreaks() const { return {boxBreaks_.data(), boxCount_}; }
#if MKW_PSP_BLOOPER_BATCH
    GrandPrixBlooperCue BlooperCue(unsigned racer) const { return blooperCues_[racer]; }
    bool BlooperStartModel(KartItem::Model& model) const
    {
        constexpr unsigned StartFrames = 70; // Original gesso.brres start CHR0.
        if (blooper_.Owner() != 0 || blooper_.Frame() > StartFrames) return false;
        model = blooperStartModel_;
        model.animationTick = blooper_.Frame() - 1;
        return true;
    }
    std::optional<KartItem::BlooperScreenPlacement> BlooperTargetModel(
        unsigned& clip, unsigned& frame, unsigned& outgoingFrame, float& outgoingWeight) const
    {
        using Phase = KartItem::BlooperScreen::Phase;
        const auto phase = blooperScreen_.Current();
        if ((phase != Phase::Attack && phase != Phase::AttackEnd) ||
            blooperAttackPlacement_.scale == 0.f) return {};
        clip = phase == Phase::Attack ? 1 : 2;
        frame = blooperScreen_.AnimationTick(frame_);
        if (phase == Phase::AttackEnd) {
            outgoingFrame = blooperScreen_.AttackFrameAtExit();
            outgoingWeight = blooperScreen_.ExitOutgoingWeight(frame_);
        }
        return blooperAttackPlacement_;
    }
#endif
    std::optional<PowSequence::ModelPose> PowModel(unsigned racer) const { return pow_.Model(racer); }
    std::span<const GrandPrixItemBoxBreak> PickupCues() const { return {pickupCues_.data(), racerCount_}; }
#if MKW_PSP_POWER_BATCH
    void OnStarKartContact(unsigned first, unsigned second);
#endif
#if MKW_PSP_CLOUD_BATCH
    void OnCloudKartContact(unsigned first, unsigned second);
#endif
#if MKW_PSP_BULLET_BATCH
    void OnBulletKartContact(unsigned first, unsigned second);
    Banana::Vector BulletModelUp(unsigned racer) const { return bullets_[racer].modelUp; }
    unsigned BulletVisualTick(unsigned racer) const { return bullets_[racer].visualTick; }
#endif
#if MKW_PSP_PICKUP_FX
    const ItemPickup::PickupPlayback& PickupEffect() const { return pickupPlayback_; }
    const ItemPickup::LightningElectricPlayback& LightningEffect() const { return lightningPlayback_; }
#if MKW_PSP_CLOUD_BATCH
    const ItemPickup::LightningElectricPlayback& CloudWarningEffect() const { return cloudWarningPlayback_; }
#endif
    const ItemPickup::LightningBank& LightningEffectBank() const { return lightningBank_; }
    const ItemPickup::LightningBoltPlayback& LightningBoltEffect() const { return lightningBolts_; }
#endif
    unsigned Tick() const { return frame_; }
#if MKW_PSP_RACE_BENCH
    void BindBenchmarkClock(uint32_t (*clock)()) { benchmarkClock_ = clock; }
    uint32_t BenchmarkUpdateUs() const { return benchmarkUpdateUs_; }
#endif

    unsigned Models(std::span<KartItem::Model> output) const
    {
        unsigned count = bananas_.Models(output);
#if MKW_PSP_SHELL_BATCH
        count += shellHolder_.Models(output.subspan(count));
#endif
#if MKW_PSP_THROWABLE_BATCH
        count += throwables_.Models(output.subspan(count));
#endif
#if MKW_PSP_BLUE_SHELL_BATCH
        if (count < output.size() && blueShellOwner_ != RedShell::NoTarget &&
            blueShell_.flight.phase != KartItem::BlueShellFlight::Phase::Explosion) {
            const auto& actor = blueShell_.shell;
            const auto& pos = actor.movement.flight.position;
            using Kinoko::EGG::Vector3f;
            const auto axis = [&](const auto& reference) -> ScePspFVector3 {
                const auto v = actor.modelRotation.rotateVector(reference);
                return {v.x, v.y, v.z};
            };
            output[count++] = {actor.objectId, {pos.x * .01f, pos.y * .01f, pos.z * .01f},
                axis(Vector3f::ex), axis(Vector3f::ey), axis(Vector3f::ez), actor.launch.scale};
        }
#endif
#if MKW_PSP_CLOUD_BATCH
        if (count < output.size() && cloudOwner_ != KartItem::NoRacer && cloudVisualTick_) {
            constexpr unsigned CloudObject = 14;
            output[count++] = {CloudObject,
                {cloudPosition_.x * .01f, cloudPosition_.y * .01f, cloudPosition_.z * .01f},
                {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, 1.f, cloudVisualTick_ - 1};
        }
#endif
        return count;
    }
    unsigned HudItem(unsigned mushrooms) const;
    float Spin() const;
    unsigned AnimationTick() const { return frame_; }
#if MKW_PSP_RACE_BENCH
    unsigned RouletteAge() const { return slots_[0].rolling ? slots_[0].age : 0; }
    bool HasHeldItem() const { return slots_[0].held != Empty; }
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
#if MKW_PSP_SHELL_BATCH
        bool shellTripleActive = false;
#endif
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
    void LoadItemRoute();
    const Kinoko::System::MapdataAreaBase* FindItemArea(const Kinoko::EGG::Vector3f& position) const;
#if MKW_PSP_SHELL_BATCH
    void UpdateShells(std::span<Kinoko::Kart::KartObject* const> racers, unsigned raceMs);
#endif
#if MKW_PSP_THROWABLE_BATCH
    void UpdateThrowables(std::span<Kinoko::Kart::KartObject* const> racers, unsigned raceMs);
#endif
#if MKW_PSP_BLUE_SHELL_BATCH
    void UpdateBlueShell(std::span<Kinoko::Kart::KartObject* const> racers, unsigned raceMs);
    bool UseBlueShell(Kinoko::Kart::KartObject& kart, unsigned owner, unsigned raceMs);
    unsigned BlueShellTarget(unsigned owner) const;
#endif
#if MKW_PSP_BULLET_BATCH
    bool UseBullet(Kinoko::Kart::KartObject& kart, unsigned racer, unsigned raceMs);
    void UpdateBullet(Kinoko::Kart::KartObject& kart, unsigned racer, unsigned raceMs);
    std::array<KartItem::BulletRoute, PositionCount> bullets_{};
#endif
    void UpdateItemRoute(const Kinoko::Kart::KartObject& kart, unsigned index);
    void CollectBoxes(Kinoko::Kart::KartObject& kart, Slot& slot, unsigned raceMs, unsigned position,
                      unsigned index);
    void UpdateSlot(Kinoko::Kart::KartObject& kart, Slot& slot, unsigned raceMs, unsigned index);
    void UpdatePow(std::span<Kinoko::Kart::KartObject* const> racers, unsigned raceMs);
    enum class ShockResult { Rejected, CancelledMega, Shrunk };
    ShockResult ApplyShock(unsigned racer, unsigned duration);
    unsigned HeldActorCount(unsigned racer) const;
    void UpdateShockDrops(Kinoko::Kart::KartObject& kart, unsigned racer, unsigned raceMs);
    void UseLightning(unsigned racer, unsigned raceMs);
#if MKW_PSP_POWER_BATCH || MKW_PSP_BULLET_BATCH || MKW_PSP_BLUE_SHELL_BATCH || MKW_PSP_THROWABLE_BATCH
    void LoseItemFromDamage(unsigned racer, unsigned attacker);
#endif
#if MKW_PSP_CLOUD_BATCH
    void UpdateCloud(unsigned raceMs);
#endif
#if MKW_PSP_BLOOPER_BATCH
    void ApplyBlooper(unsigned racer, unsigned raceMs);
#endif
    unsigned RollAward(unsigned position, unsigned tableIndex) const;
    unsigned RollPreview(unsigned previous, unsigned racer) const;
    static void Log(const char* event, unsigned id, unsigned raceMs);
    void* soundContext_ = nullptr;
    Banana::RaceActors::SoundCallback sound_ = nullptr;
    Banana::RaceActors::SoundCallback loopSound_ = nullptr;
    BoxSoundCallback boxSound_ = nullptr;
    bool rouletteSoundActive_ = false;
    std::array<GrandPrixItemBox, MaxBoxes> boxes_{};
    std::array<GrandPrixItemBoxBreak, MaxBoxes> boxBreaks_{};
    std::array<GrandPrixItemBoxBreak, PositionCount> pickupCues_{};
#if MKW_PSP_PICKUP_FX
    std::array<uint8_t, 12288> pickupData_{};
    ItemPickup::EmitterBank pickupBank_;
    ItemPickup::PickupPlayback pickupPlayback_;
    std::vector<uint8_t> lightningData_;
    ItemPickup::LightningBank lightningBank_;
    ItemPickup::LightningElectricPlayback lightningPlayback_;
#if MKW_PSP_CLOUD_BATCH
    ItemPickup::LightningElectricPlayback cloudWarningPlayback_;
#endif
    ItemPickup::LightningBoltPlayback lightningBolts_;
    std::array<ItemPickup::LightningElectricPlayback::Attachment, PositionCount> lightningAttachments_{};
    std::array<ItemPickup::LightningBoltPlayback::Strike, PositionCount> lightningStrikes_{};
#endif
#if MKW_PSP_PICKUP_FX || MKW_PSP_BLOOPER_BATCH
    uint32_t itemEffectsSeed_ = 0;
#endif
    std::array<BoxCollision, MaxBoxes> boxCollisions_{};
    ItemBoxVisual::BoxIndex::Mask growingOrHiddenBoxes_{};
    ItemBoxVisual::BoxIndex boxIndex_;
    std::array<ItemTable, 2> tables_{};
    std::array<Slot, PositionCount> slots_{};
    std::array<unsigned, PositionCount> places_{};
    PowSequence pow_;
#if MKW_PSP_CLOUD_BATCH
    KartItem::ThunderCloudClock cloudClock_{};
    KartItem::CloudFollow cloudFollow_;
    std::array<KartItem::CloudOwnerMotion, PositionCount> cloudOwnerMotion_{};
    Banana::Vector cloudPosition_{};
    unsigned cloudVisualTick_ = 0;
    unsigned cloudOwner_ = KartItem::NoRacer;
#endif
#if MKW_PSP_BLOOPER_BATCH
    KartItem::BlooperDeployment blooper_;
    KartItem::Model blooperStartModel_{};
    unsigned blooperLockUntil_ = 0;
    KartItem::BlooperScreen blooperScreen_;
    KartItem::BlooperScreenPlacement blooperAttackPlacement_;
    std::array<GrandPrixBlooperCue, PositionCount> blooperCues_{};
#endif
    Banana::RaceActors bananas_;
#if MKW_PSP_SHELL_BATCH
    KartItem::ShellHolder shellHolder_;
    std::array<KartItem::ShellOwnerState, PositionCount> shellOwners_{};
    std::array<KartItem::ShellOwner, PositionCount> shellSamples_{};
#endif
#if MKW_PSP_THROWABLE_BATCH
    KartItem::ThrowableRace throwables_;
    std::array<KartItem::ShellOwnerState, PositionCount> throwableOwners_{};
    std::array<KartItem::ShellOwner, PositionCount> throwableSamples_{};
#endif
#if MKW_PSP_BLUE_SHELL_BATCH
    KartItem::BlueShellLaunchState blueShell_{};
    KartItem::ShellOwnerState blueShellOwnerSample_{};
    unsigned blueShellOwner_ = RedShell::NoTarget;
    unsigned blueShellSamePointTarget_ = RedShell::NoTarget;
    unsigned blueShellLoop_ = 0;
#endif
    KartItem::RouteData itemRoute_;
    KartItem::RacerRouteState<PositionCount> racerRoutes_;
    KartItem::RacerRouteAreas itemRouteAreas_;
    std::vector<const Kinoko::System::MapdataAreaBase*> sortedItemAreas_;
    std::vector<uint8_t> areaItemPoints_;
    std::array<uint8_t, 256> respawnItemPoints_{};
    std::array<bool, PositionCount> itemRouteRespawning_{};
    unsigned respawnItemCount_ = 0;
    bool itemRouteLoaded_ = false;
    bool bananaActorsLoaded_ = false;
    unsigned boxCount_ = 0, frame_ = 0, lightningLockUntil_ = 0;
#if MKW_PSP_RACE_BENCH
    uint32_t (*benchmarkClock_)() = nullptr;
    uint32_t benchmarkUpdateUs_ = 0;
#endif
    std::array<bool, PositionCount> lightningRecoveryPending_{};
    std::array<ItemPickup::LightningVisualState, PositionCount> lightningVisual_{};
    std::array<bool, PositionCount> lightningElectricSound_{};
    std::array<KartItem::ShockTetherDrop, PositionCount> shockDrops_{};
    std::array<bool, PositionCount> starSoundActive_{};
    std::array<bool, PositionCount> megaSoundActive_{};
    unsigned racerCount_ = 1;
#if MKW_PSP_RACE_BENCH
    unsigned qaPosition_ = 0, qaCharges_ = 0;
    bool qaItemTrace_ = false, qaWasBoosting_ = false;
#endif
};
