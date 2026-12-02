#pragma once

#include "race-smoke-curves.h"

#include "egg/math/Math.hh"

#include <cmath>

namespace RaceFx {

struct ExhaustBurstBirth {
    std::array<float, 3> velocity;
    float stepScale;
};

// Point-form configuration shared by rk_gasSmokeOneT and rk_gasSmokeOneTS.
class ExhaustBurstPoint {
public:
    bool BindEmitter(std::span<const std::uint8_t> emitter)
    {
        *this = {};
        const auto parameters = SmokeCurve::EmitterParameters(emitter);
        if (parameters.size() < 140 || SmokeCurve::Read32(parameters.data() + 4) != 9 ||
            parameters[12] != 0)
            return false;
        const auto word = [&](unsigned offset) { return SmokeCurve::Read32(parameters.data() + offset); };
        for (unsigned offset : {28u, 32u, 36u, 40u, 44u, 48u, 60u, 64u, 68u, 72u, 80u, 92u}) {
            if (word(offset))
                return false;
        }
        // The supplied axis rotates +Y into -Z using the fixed-index table.
        if (word(84) != 0x3fc90fdbu || word(88) != 0x40490fdbu)
            return false;

        const auto field = SmokeCurve::FindParticleCurve(emitter, 7, 1);
        if (field.size() != 40 || field[0] != 0xac ||
            SmokeCurve::Read32(field.data() + 12) || SmokeCurve::Read32(field.data() + 16) ||
            SmokeCurve::Read32(field.data() + 20) || SmokeCurve::Read32(field.data() + 24) ||
            SmokeCurve::Read32(field.data() + 28) != 8 || SmokeCurve::Read32(field.data() + 32) != 0x02000000)
            return false;

        const auto duration = SmokeCurve::Read16(parameters.data() + 8);
        const auto life = SmokeCurve::Read16(parameters.data() + 10);
        const auto rate = std::bit_cast<float>(word(16));
        const auto radial = std::bit_cast<float>(word(56));
        const auto power = std::bit_cast<float>(word(76));
        const auto damping = std::bit_cast<float>(SmokeCurve::Read32(field.data() + 36));
        if (!duration || duration == 0xffff || !life || !std::isfinite(rate) || rate <= 0.0f ||
            !std::isfinite(radial) || !std::isfinite(power) || !std::isfinite(damping) ||
            parameters[20] || parameters[21])
            return false;

        if (!rate_.Bind(emitter, 8) || !axisPower_.Bind(emitter, 92) ||
            rate_.Sample(0, duration) != rate || axisPower_.Sample(0, duration) != power)
            return false;
        duration_ = duration;
        life_ = life;
        countSpread_ = float(parameters[15]) / 100.0f;
        radial_ = radial;
        speedSpread_ = 0.01f * float(static_cast<std::int8_t>(parameters[54]));
        stepSpread_ = 0.01f * float(static_cast<std::int8_t>(parameters[55]));
        drag_ = damping - 1.0f;
        return true;
    }

    unsigned Duration() const { return duration_; }
    std::uint16_t Lifetime() const { return life_; }
    float Rate(unsigned age = 0) const { return duration_ ? rate_.Sample(age, duration_) : 0.0f; }
    float CountSpread() const { return countSpread_; }

    // PAL 80038110 point emission and 80037630 velocity generation.
    // Life spread is zero in both supplied resources, so there is no draw for it.
    ExhaustBurstBirth Spawn(std::uint32_t& seed, unsigned age = 0) const
    {
        using Kinoko::EGG::Mathf::SinCosFIdx;
        const float uniformX = 2.0f * Unit(seed) - 1.0f;
        const float x = uniformX * (0.66f + 0.34f * std::abs(uniformX));
        const float radius = Kinoko::EGG::Mathf::sqrt(1.0f - x * x);
        const float angle = 2.0f * (0x1.921fb6p+1f * Unit(seed));
        const auto [sine, cosine] = SinCosFIdx(angle * 0x1.45f306p+5f);
        const float speed = speedSpread_ == 0.0f ? 1.0f : 1.0f - speedSpread_ * (2.0f * Unit(seed) - 1.0f);
        const float stepScale = 1.0f + stepSpread_ * Unit(seed);
        // Adding the fixed axis also turns a radial negative zero into +0.
        return {{(x * radial_ + 0.0f) * speed, ((cosine * radius) * radial_ + 0.0f) * speed,
                 ((sine * radius) * radial_ - axisPower_.Sample(age, duration_)) * speed}, stepScale};
    }

    // ParticleManager advances velocity through the authored command-7
    // drag, then integrates using each particle's own step scale.
    void Advance(std::array<float, 3>& position, std::array<float, 3>& velocity, float stepScale) const
    {
        for (unsigned axis = 0; axis < velocity.size(); ++axis) {
            const float fieldVelocity = velocity[axis] * drag_;
            velocity[axis] += fieldVelocity;
            position[axis] += velocity[axis] * stepScale;
        }
    }

private:
    // Emitter::CalcAnimation directs command 11 to AnimCurveExecuteF32.
    // These two supplied records use a single sampled channel or two direct keys.
    class Curve {
    public:
        bool Bind(std::span<const std::uint8_t> emitter, unsigned parameter)
        {
            bytes_ = SmokeCurve::FindEmitterCurve(emitter, 11, parameter);
            if (bytes_.size() < 32 || bytes_[3] != 1 || (bytes_[4] & 0x7f) != 0x10 ||
                bytes_[5] != 1)
                return false;
            for (unsigned offset : {16u, 20u, 24u, 28u})
                if (SmokeCurve::Read32(bytes_.data() + offset))
                    return false;
            const auto count = SmokeCurve::Read16(bytes_.data() + 8);
            const auto keyBytes = SmokeCurve::Read32(bytes_.data() + 12);
            if (count < 2 || keyBytes != bytes_.size() - 32)
                return false;
            if (bytes_[0] == 0xab)
                return keyBytes == 4u * count;
            if (bytes_[0] != 0xac || keyBytes != 36 || SmokeCurve::Read16(bytes_.data() + 32) != 2)
                return false;
            const auto* keys = bytes_.data() + 36;
            return SmokeCurve::Read16(keys) == 0 && SmokeCurve::Read16(keys + 16) == count - 1 &&
                keys[2] == 0 && keys[18] == 0 && (keys[4] & 3u) <= 1;
        }

        float Sample(unsigned age, std::uint16_t duration) const
        {
            const unsigned last = SmokeCurve::Read16(bytes_.data() + 8) - 1;
            const float frame = bytes_[4] & 0x80 ? SmokeCurve::Frame(age, duration, last) :
                static_cast<float>(std::min(age, last));
            if (bytes_[0] == 0xab)
                return ReadFloat(32 + 4 * static_cast<unsigned>(frame));
            const float first = ReadFloat(48);
            const float lastValue = ReadFloat(64);
            if (frame >= last)
                return lastValue;
            const float t = frame / static_cast<float>(last);
            const float change = bytes_[40] & 1 ? SmokeCurve::EaseChange(t, lastValue - first, bytes_[40])
                                                : t * (lastValue - first);
            return first + change;
        }

    private:
        float ReadFloat(unsigned offset) const
        {
            return std::bit_cast<float>(SmokeCurve::Read32(bytes_.data() + offset));
        }

        std::span<const std::uint8_t> bytes_;
    };

    static float Unit(std::uint32_t& seed)
    {
        seed = seed * 214013u + 2531011u;
        return float(seed >> 16) / 65536.0f;
    }

    unsigned duration_ = 0;
    std::uint16_t life_ = 0;
    Curve rate_, axisPower_;
    float countSpread_ = 0.0f;
    float radial_ = 0.0f;
    float speedSpread_ = 0.0f;
    float stepSpread_ = 0.0f;
    float drag_ = 0.0f;
};

}
