#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>

// Native state from PAL UsePow, PowMgr::DeployPow, and PowMgr::Update.
class PowSequence {
public:
    static constexpr unsigned InitialTicks = 159;
    static constexpr unsigned AwardLockTicks = 1200;

    struct Cues {
        unsigned modelPulse = 0;
        unsigned shockwave = 0;
    };

    void Use(unsigned racer, std::span<const unsigned> places, unsigned raceTick)
    {
        // UsePow resets SlotData and consumes a unit even if a deployment is active.
        lockedUntil_ = raceTick + AwardLockTicks;
        if (remaining_) return;

        remaining_ = InitialTicks;
        owner_ = racer;
        targets_ = 0;
        const auto ownerPlace = places[racer];
        for (unsigned index = 0; index < places.size(); ++index) {
            if (index != owner_ && places[index] <= ownerPlace)
                targets_ |= uint16_t(1u << index);
        }
    }

    Cues Advance()
    {
        if (!remaining_) return {};
        --remaining_;
        for (unsigned i = 0; i < ModelTicks.size(); ++i) {
            if (remaining_ == ModelTicks[i]) return {i + 1, 0};
            if (remaining_ == WaveTicks[i]) return {0, i + 1};
        }
        return {};
    }

    struct ModelPose { unsigned clip, frame, materialElapsed; };

    std::optional<ModelPose> Model(unsigned racer) const
    {
        if (!remaining_ || !Targets(racer)) return std::nullopt;
        for (unsigned clip = ModelTicks.size(); clip != 0; --clip) {
            const auto start = ModelTicks[clip - 1];
            if (remaining_ <= start) {
                // PowMgr::AnimateModel selects attack1–attack3, all 60-frame
                // CHR0s linked by PowScreen's constructor at 807B2540.
                // Slots 1 and 2 start with attack1 and keep advancing when
                // later pulses change the active skeletal animation.
                return ModelPose{clip - 1, start - remaining_, ModelTicks.front() - remaining_};
            }
        }
        return std::nullopt;
    }

    bool Targets(unsigned racer) const { return (targets_ & (1u << racer)) != 0; }
    bool AwardLocked(unsigned raceTick) const { return lockedUntil_ && raceTick <= lockedUntil_; }
    unsigned Remaining() const { return remaining_; }
    unsigned Owner() const { return owner_; }

private:
    static constexpr std::array<unsigned, 3> ModelTicks{158, 110, 60};
    static constexpr std::array<unsigned, 3> WaveTicks{143, 95, 45};
    unsigned remaining_ = 0, owner_ = 0, lockedUntil_ = 0;
    uint16_t targets_ = 0;
};
