#pragma once

#include "race-smoke-curves.h"

#include <cmath>

namespace RaceFx {

// nw4r::ef::EmitterFormPoint::Emission (80038110), using the authored
// continuous smoke's point form, fixed exhaust axis and velocity settings.
class ContinuousSmokePoint {
public:
    bool BindEmitter(std::span<const std::uint8_t> emitter)
    {
        *this = {};
        const auto parameters = SmokeCurve::EmitterParameters(emitter);
        if (parameters.size() < 140 || SmokeCurve::Read32(parameters.data() + 4) != 9 ||
            parameters[12] != 0 || parameters[54] != 0 || parameters[55] != 0)
            return false;
        for (std::size_t offset : {28u, 32u, 36u, 40u, 44u, 48u, 56u, 60u, 64u, 68u, 72u, 80u, 92u}) {
            if (SmokeCurve::Read32(parameters.data() + offset) != 0)
                return false;
        }
        // The original fixed-index trig table turns unit +Y into exact -Z
        // with the supplied quarter-turn X and half-turn Y angles.
        if (SmokeCurve::Read32(parameters.data() + 84) != 0x3fc90fdbu ||
            SmokeCurve::Read32(parameters.data() + 88) != 0x40490fdbu)
            return false;

        const auto field = SmokeCurve::FindParticleCurve(emitter, 7, 1);
        if (field.size() != 40 || field[0] != 0xac ||
            SmokeCurve::Read32(field.data() + 12) || SmokeCurve::Read32(field.data() + 16) ||
            SmokeCurve::Read32(field.data() + 20) || SmokeCurve::Read32(field.data() + 24) ||
            SmokeCurve::Read32(field.data() + 28) != 8 || SmokeCurve::Read32(field.data() + 32) != 0x02000000)
            return false;
        const auto lifetime = SmokeCurve::Read16(parameters.data() + 10);
        const auto power = std::bit_cast<float>(SmokeCurve::Read32(parameters.data() + 76));
        const auto damping = std::bit_cast<float>(SmokeCurve::Read32(field.data() + 36));
        if (!lifetime || !std::isfinite(power) || !std::isfinite(damping))
            return false;

        velocityZ_ = -power;
        dampingDelta_ = damping - 1.0f;
        lifetime_ = lifetime;
        return true;
    }

    std::uint16_t BaseLifetime() const { return lifetime_; }

    std::array<float, 3> SpawnVelocity(std::uint32_t& emitterSeed) const
    {
        // The point form advances twice for direction and once for scale,
        // even when the authored random direction and scale have zero weight.
        for (unsigned i = 0; i < 3; ++i)
            emitterSeed = emitterSeed * 214013u + 2531011u;
        return {0.0f, 0.0f, velocityZ_};
    }

    // ParticleManager::Calc, PAL 800340E0, 80034878 and 80034E24.
    // Apply the field to velocity before integrating position at the source
    // continuous point's unit step scale.
    void Advance(std::array<float, 3>& position, std::array<float, 3>& velocity) const
    {
        for (unsigned axis = 0; axis < velocity.size(); ++axis) {
            const float fieldVelocity = velocity[axis] * dampingDelta_;
            velocity[axis] += fieldVelocity;
            position[axis] += velocity[axis];
        }
    }

private:
    float velocityZ_ = 0.0f;
    float dampingDelta_ = 0.0f;
    std::uint16_t lifetime_ = 0;
};

}
