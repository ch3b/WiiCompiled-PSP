#pragma once

#include "item-pickup-curve.h"
#include "item-pickup-motion.h"

namespace BoostEffects {

class SmokeEmission {
public:
    bool Bind(ItemPickup::EmitterRecord record)
    {
        *this = {};
        const auto source = record.EmitterParameters();
        if (source.size() < 140 || record.StartDelay() || source[14] || source[15] ||
            source[24] || source[25])
            return false;

        const auto duration = record.Duration();
        if (duration == 25) {
            if (record.EmitterCurveCount() != 2)
                return false;
            const auto speed = record.EmitterCurve(0);
            if (speed.size() != 68 || speed[0] != 0xac || speed[1] != 92 || speed[2] != 11 ||
                speed[3] != 1 || speed[4] != 0x10 || speed[8] || speed[9] != duration ||
                speed[32] || speed[33] != 2 || speed[36] || speed[37] || speed[40] ||
                speed[52] || speed[53] != 24 || speed[56])
                return false;
            firstSpeed_ = ItemPickup::ReadFloat(speed.data() + 48);
            lastSpeed_ = ItemPickup::ReadFloat(speed.data() + 64);
            const auto curve = record.EmitterCurve(1);
            if (curve.size() != 132 || curve[0] != 0xab || curve[1] != 8 || curve[2] != 11 ||
                curve[3] != 1 || curve[4] != 0x90 ||
                curve[8] || curve[9] != duration ||
                curve[12] || curve[13] || curve[14] || curve[15] != 100)
                return false;
            rates_ = curve.subspan(32);
        } else if (duration != 65535 || record.EmitterCurveCount()) {
            return false;
        }
        base_ = record.BaseEmissionCount();
        if (base_ != .5f && base_ != 1.f) return false;
        duration_ = duration;
        if (rates_.empty()) firstSpeed_ = ItemPickup::ReadFloat(source.data() + 76);
        return true;
    }

    void Start()
    {
        age_ = 0;
        carry_ = 0.f;
        active_ = duration_ != 0;
    }

    void Stop() { active_ = false; }

    struct Sample {
        unsigned births;
        float directionalSpeed;
    };

    Sample Tick()
    {
        if (!active_ || (duration_ != 65535 && age_ >= duration_)) return {};
        const float rate = rates_.empty() ? base_ : ItemPickup::ReadFloat(rates_.data() + age_ * 4);
        // 8002906C carries fractional births. The initial flag installed
        // by 80027F90 forces one initial birth for a nonzero authored rate.
        carry_ += rate;
        if (age_ == 0 && rate > 0.f && carry_ < 1.f) carry_ = 1.f;
        const unsigned births = unsigned(carry_);
        carry_ -= float(births);
        const float directionalSpeed = rates_.empty() ? firstSpeed_ : firstSpeed_ + (lastSpeed_ - firstSpeed_) * (float(age_) / 24.f);
        ++age_;
        return {births, directionalSpeed};
    }

private:
    float firstSpeed_{}, lastSpeed_{};
    std::span<const uint8_t> rates_;
    unsigned age_{}, duration_{};
    float base_{}, carry_{};
    bool active_{};
};

}
