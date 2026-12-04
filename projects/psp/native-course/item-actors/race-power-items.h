#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace KartItem {

constexpr unsigned NoRacer = 12;

struct PowerRacer {
    bool finished, excludedFromInk;
};

struct VehiclePower {
    unsigned starTicks = 0, megaTicks = 0;
    bool megaEnding = false;

    // Kart::Movement::ActivateStar at 80580268, StaticR 808B5AB8.
    constexpr void ActivateStar() { starTicks = 450; }

    // Kart::Movement::ActivateMega at 80580B14, StaticR 808B59C4.
    constexpr void ActivateMega()
    {
        megaTicks = 450;
        megaEnding = false;
    }

    struct Cues { bool starEnd, megaWarning, megaEnd; };

    // The original movement timers tick before presentation updates.
    constexpr Cues Tick()
    {
        Cues cues{};
        if (starTicks) cues.starEnd = --starTicks == 0;
        if (megaTicks) {
            cues.megaEnd = --megaTicks == 0;
            cues.megaWarning = megaTicks && megaTicks <= 25 && !megaEnding;
            megaEnding |= cues.megaWarning;
        }
        return cues;
    }
};

// GessoMgr::DeployBlooper (807A9278) adds 30 to the first model clip's
// final frame. The supplied gesso.brres start clip ends at frame 70.
// GessoMgr::Update reads the racer-indexed permutation at 808D1DA0
// to start the camera actor at ApplyFrame + 3 * the entry.
constexpr unsigned BlooperScreenDelay(unsigned racer)
{
    constexpr std::array<unsigned, 12> Order{3, 1, 4, 11, 5, 9, 2, 6, 10, 8, 7, 0};
    return 3 * Order[racer];
}

struct BlooperScreenPlacement { float height, depth, scale; };

constexpr BlooperScreenPlacement BlooperAttackPlacement(unsigned character)
{
    // GessoMgr::ApplyBlooper indexes StaticR 808A5860 and 808A586C
    // by GetCharacterWeightClass (8081CD3C). IDs follow the three source tables.
    constexpr std::array<uint8_t, 48> WeightClass{
        1,0,2,2,0,0,0,1,0,2,1,2,0,0,0,1,
        1,1,1,2,1,2,2,2,0,0,0,0,0,0,1,1,
        1,1,1,1,2,2,2,2,2,2,1,0,2,1,1,2,
    };
    constexpr std::array<float, 3> Depth{.85f,1.f,1.4f};
    constexpr std::array<float, 3> Scale{.39f,.41f,.44f};
    if (character >= WeightClass.size()) return {};
    const auto weight = WeightClass[character];
    return {1.8f,Depth[weight],Scale[weight]};
}

class BlooperDeployment {
public:
    static constexpr unsigned ApplyFrame = 70 + 30;

    constexpr bool Start(unsigned owner)
    {
        if (owner_ != NoRacer) return false;
        owner_ = owner;
        frame_ = 1;
        return true;
    }

    constexpr unsigned Tick()
    {
        if (owner_ == NoRacer) return NoRacer;
        if (++frame_ < ApplyFrame) return NoRacer;
        const unsigned ready = owner_;
        owner_ = NoRacer;
        return ready;
    }

    constexpr unsigned Owner() const { return owner_; }
    constexpr unsigned Frame() const { return frame_; }

private:
    unsigned owner_ = NoRacer;
    unsigned frame_ = 0;
};

class BlooperScreen {
public:
    enum class Phase { Hidden, Pending, Attack, AttackEnd };
    struct TickResult { bool startedAttack = false, startedExit = false; };

    constexpr void Schedule(unsigned applyTick, unsigned racer)
    {
        nextTick_ = applyTick + BlooperScreenDelay(racer);
        phase_ = Phase::Pending;
    }

    constexpr Phase Current() const { return phase_; }

    constexpr TickResult Tick(unsigned tick, bool rejectsInk)
    {
        if (phase_ == Phase::Hidden || tick < nextTick_) return {};
        if (phase_ == Phase::Pending) {
            phase_ = Phase::Attack;
            return {true, false};
        }
        const unsigned elapsed = tick - nextTick_;
        if (phase_ == Phase::Attack) {
            // GessoMgr::Update 807A9604 switches an active attack
            // to attack_end from frame 148 if the target rejects ink.
            if (elapsed >= AttackFrames) {
                phase_ = Phase::Hidden;
            } else if (elapsed >= EndAllowedFrame && rejectsInk) {
                phase_ = Phase::AttackEnd;
                exitAttackFrame_ = elapsed;
                nextTick_ = tick;
                return {false, true};
            }
        } else if (elapsed >= ExitFrames) {
            phase_ = Phase::Hidden;
        }
        return {};
    }

    constexpr unsigned AnimationTick(unsigned tick) const { return tick - nextTick_; }

    // 807A9608 binds attack_end and sets slot 0's blend decrement to .1.
    // Keep the outgoing animation clock when the exit starts at frame zero.
    constexpr unsigned AttackFrameAtExit() const { return exitAttackFrame_; }

    constexpr float ExitOutgoingWeight(unsigned tick) const
    {
        float weight = 1.f;
        const auto elapsed = AnimationTick(tick);
        if (elapsed >= 10) return 0.f;
        for (unsigned i = 0; i < elapsed; ++i) weight -= .1f;
        return weight;
    }

private:
    static constexpr unsigned EndAllowedFrame = 148; // StaticR 808A5878.
    static constexpr unsigned AttackFrames = 176, ExitFrames = 80; // Authored gesso.brres CHR0.
    unsigned nextTick_ = 0;
    unsigned exitAttackFrame_ = 0;
    Phase phase_ = Phase::Hidden;
};

// 807A972C walks positions ahead of the Blooper owner. Keep the original
// three, two and one ink splat groups for places 1–4, 5–8 and 9–12.
constexpr std::array<uint8_t, NoRacer> BlooperTargets(unsigned owner, unsigned ownerPlace,
    std::span<const unsigned> racersByPlace, std::span<const PowerRacer> racers)
{
    std::array<uint8_t, NoRacer> splats{};
    for (unsigned place = 1; place < ownerPlace && place <= racersByPlace.size(); ++place) {
        const auto racer = racersByPlace[place - 1];
        if (racer != owner && racer < splats.size() && racer < racers.size() && !racers[racer].excludedFromInk)
            splats[racer] = uint8_t(3 - (place - 1) / 4);
    }
    return splats;
}

// ObjKouraTogezo::CalcTargetedPlayerId, ordinary race branch 807AC3F4.
constexpr unsigned BlueShellTarget(unsigned owner, bool canTargetOwner, bool canTargetFinished,
    std::span<const unsigned> racersByPlace, std::span<const PowerRacer> racers)
{
    for (unsigned rank = 0; rank < racersByPlace.size(); ++rank) {
        const auto racer = racersByPlace[rank];
        if (racer >= racers.size() || (racers[racer].finished && !canTargetFinished)) continue;
        if (racer != owner || canTargetOwner || rank == 0) return racer;
    }
    return NoRacer;
}

struct ThunderCloudClock {
    unsigned age = 0;
    unsigned transferCooldown = 0;
    bool warningActive = false;
    float warningEffectStrength = 0.f;
    struct Cues { bool warningDue, shockDue, finishDue; };

    // Local ownership handover (807B0B4C, 807B1108).
    constexpr bool Transfer()
    {
        if (transferCooldown || age >= 598) return false;
        age = std::min(age, 480u);
        transferCooldown = 45;
        return true;
    }

    // ObjKumo::Update advances the item-owned clock independently of its
    // current owner. The strike and final removal use separate ticks.
    constexpr Cues Tick()
    {
        if (transferCooldown) --transferCooldown;
        ++age;
        // ObjKumo stores the effect strength at +460. Its sound edge uses
        // a separate pulse flag at +464, so the effect can outlive each cue.
        const bool warning = UpdateWarningEffect();
        const bool warningDue = warning && !warningActive;
        warningActive = warning;
        return {warningDue, age == 600, age == 690};
    }

private:
    constexpr bool UpdateWarningEffect()
    {
        // 807B0188–807B02AC. The phase, pulse width and period tables are
        // followed by the five increments at StaticR 808A5EF0.
        constexpr std::array<unsigned, 10> Phase{0, 1, 1, 1, 2, 2, 2, 3, 3, 4};
        constexpr std::array<unsigned, 5> Width{6, 6, 5, 5, 5};
        constexpr std::array<unsigned, 5> Period{15, 15, 14, 13, 13};
        constexpr std::array<float, 5> Increment{2.5f, 2.5f, 3.f, 3.5f, 3.5f};
        if (age >= 600) return false;
        const unsigned phase = Phase[age / 60];
        const unsigned withinPhase = age % 60;
        const unsigned position = withinPhase % Period[phase];
        const bool pulse = phase != 0 && (phase == 4 || withinPhase / Period[phase] < phase) &&
                           position < Width[phase];
        if (pulse)
            warningEffectStrength = std::min(15.f, warningEffectStrength + Increment[phase]);
        else if (phase == 4)
            warningEffectStrength = std::max(0.f, warningEffectStrength - float(position));
        warningEffectStrength = std::max(0.f, warningEffectStrength - .4f);
        return pulse;
    }
};

enum BulletPointFlag : uint8_t {
    BulletSetting1 = 1,
    BulletSetting2 = 2,
    BulletSetting3 = 4,
    BulletOnes = 8,
    BulletTens = 16,
    BulletHundreds = 32,
};

// Kart::Killer::UpdateSettings (8059D2D4) reads the final two ITPT
// halfwords as signed values. The second packs independent decimal switches.
constexpr uint8_t BulletPointFlags(std::array<uint16_t, 2> settings)
{
    const auto mode = settings[0];
    uint8_t flags = mode >= 1 && mode <= 3 ? uint8_t(1u << (mode - 1)) : uint8_t(0);
    const int switches = int16_t(settings[1]);
    if (switches <= 0) return flags;
    if (switches % 10 == 1) flags |= BulletOnes;
    if (switches % 100 / 10 == 1) flags |= BulletTens;
    if (switches % 1000 / 100 == 1) flags |= BulletHundreds;
    return flags;
}

// Kart::Killer::UpdateGravity (8059D44C) takes the first two route
// modes directly. Other modes sample the source ground query on entry.
struct BulletGravityState {
    bool groundSampled = false;
    bool liftTarget = false; // Kart::Killer +61, read by 8059CF04.

    template <class SampleGround>
    constexpr void Update(uint8_t flags, SampleGround sampleGround)
    {
        if (flags & BulletSetting1) {
            groundSampled = liftTarget = false;
        } else if (flags & BulletSetting2) {
            groundSampled = false;
            liftTarget = true;
        } else if (!groundSampled && sampleGround(!(flags & BulletSetting3))) {
            groundSampled = liftTarget = true;
        }
    }
};

// Kart::Killer::Activate indexes this StaticR table (80891FB0) with
// the active player count and subtracts the result from the starting place.
constexpr unsigned BulletTargetPlace(unsigned place, unsigned racers)
{
    constexpr std::array<unsigned, NoRacer> OvertakeByCount{1, 1, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5};
    const auto overtake = OvertakeByCount[std::clamp(racers, 1u, NoRacer) - 1];
    return place > overtake ? place - overtake : 1;
}

struct BulletDuration {
    unsigned age = 0;
    unsigned targetPlace = NoRacer;
    bool ending = false;
    bool finished = false;

    // Kart::Killer::UpdateDuration at 8059CC60. Limits are the halfwords
    // at 808B6828, 808B682A and 808B6840 in the supplied StaticR table.
    constexpr float Tick(unsigned place, bool inCannon, bool keepActive)
    {
        constexpr unsigned Limit = 480, RankCheckAfter = 180, ExitTicks = 70;
        if (finished) return 1.f;
        ++age;
        if (ending) {
            const float progress = float(age) / float(ExitTicks);
            if (age == ExitTicks && !keepActive) finished = true;
            return progress;
        }
        const bool reachedRank = place == 1 || place <= targetPlace;
        if ((age > Limit || (age > RankCheckAfter && reachedRank)) && !inCannon && !keepActive) {
            ending = true;
            age = 0;
        } else {
            age = std::min(age, Limit + 1);
        }
        return 0.f;
    }
};

}
