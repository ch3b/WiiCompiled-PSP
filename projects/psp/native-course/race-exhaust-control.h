#pragma once

#include <cstdint>

namespace RaceFx {

// The booleans with an offset in their name still require a binding in the
// native effect actor. They have the same meaning as the stock FX inputs.
struct ExhaustInputs {
    std::int32_t countdownRemaining;
    std::uint32_t stage;
    std::uint32_t nextStage;
    std::uint16_t suppressionDuration;
    std::uint32_t suppressionElapsed;
    std::uint32_t updatesSinceActivation;
    std::uint16_t emissionControl;
    std::uint8_t activeSockets;
    std::uint8_t allocatedContinuous;
    std::uint8_t allocatedPulse;
    std::uint8_t suppressedPulseSockets;
    bool countdownGate;
    bool accelerateStart;
    bool priorAccelerationPulse;
    bool effectSuppress187;
    bool inAction;
    bool thunderActive;
    bool effectSuppress1940;
    bool extraSuppress342;
    bool extraSuppress12;
};

struct ExhaustCommands {
    bool countdownSuppressed;
    bool durationSuppressed;
    bool accelerationPulse;
    bool updateContinuous;
    std::uint8_t createPulse;
    std::uint8_t killContinuous;
};

struct ContinuousExhaustRange {
    float idleRate, fullSpeedRate;
    float idleLife, fullSpeedLife;
    std::uint8_t idleAlpha, fullSpeedAlpha;
};

struct ContinuousExhaustUpdate {
    float emissionRatio;
    std::uint16_t particleLife;
    std::uint8_t alpha;
    std::uint8_t sockets;
    bool setRatio, setLife, setColor;
};

struct ContinuousExhaustInputs {
    float speed, softSpeedLimit;
    std::uint8_t activeSockets, allocatedSockets, suppressedSockets;
    bool halveRate;
    bool holdRatio, holdLife, holdColor;
};

// Effects::Player reset selects the original tuning values at 806B13D4.
// Fields +16/+17/+19 select the reduced profile, followed by +18/+20.
constexpr ContinuousExhaustRange SelectContinuousExhaustRange(bool reducedView, bool minimumView)
{
    if (reducedView)
        return {0.075f, 0.5f, 12.0f, 3.0f, 135, 78};
    if (minimumView)
        return {0.05f, 0.2f, 10.0f, 3.0f, 135, 78};
    return {0.2f, 1.0f, 12.0f, 4.0f, 135, 30};
}

// Effects::Player::UpdateValues floors the kart's soft speed limit at 50
// before 806A3D48 derives the emitter overrides from velocity magnitude.
constexpr ContinuousExhaustUpdate UpdateContinuousExhaust(
    const ContinuousExhaustRange& range, const ContinuousExhaustInputs& input)
{
    const float speedLimit = input.softSpeedLimit < 50.0f ? 50.0f : input.softSpeedLimit;
    const float speed = input.speed;
    const float clampedSpeed = speed >= speedLimit ? speedLimit : (speed < 0.0f ? 0.0f : speed);
    const float rateIncrease = clampedSpeed * ((range.fullSpeedRate - range.idleRate) / speedLimit);
    const float lifeDecay = clampedSpeed * ((range.idleLife - range.fullSpeedLife) / speedLimit);
    const float alphaDecay = clampedSpeed * (float(range.idleAlpha - range.fullSpeedAlpha) / speedLimit);
    const float ratio = range.idleRate + rateIncrease;
    return {
        input.halveRate ? 0.5f * ratio : ratio,
        static_cast<std::uint16_t>(range.idleLife - lifeDecay),
        static_cast<std::uint8_t>(float(range.idleAlpha) - alphaDecay),
        static_cast<std::uint8_t>(input.activeSockets & input.allocatedSockets & ~input.suppressedSockets & 0x0f),
        !input.holdRatio, !input.holdLife, !input.holdColor,
    };
}

// nw4r::ef::Emitter::Emission (80028E90). Only the short split-screen
// exhaust burst uses randomized emission counts.
constexpr float RandomizeExhaustRatio(float ratio, float spread, std::uint32_t& seed)
{
    if (spread == 0.0f)
        return ratio;
    seed = seed * 214013u + 2531011u;
    const float unit = float(seed >> 16) / 65536.0f;
    const float variance = (2.0f * unit - 1.0f) * (ratio * spread);
    return ratio + variance;
}

// The supplied exhaust emitters use fractional counts and a zero interval.
struct ExhaustEmission {
    float remainder = 0.0f;
    bool first = true;

    constexpr unsigned Step(float requestedRatio, float effectiveRatio)
    {
        remainder += effectiveRatio;
        if (first && requestedRatio != 0.0f && remainder < 1.0f)
            remainder = 1.0f;
        first = false;
        if (remainder < 1.0f)
            return 0;
        const auto count = static_cast<unsigned>(remainder);
        remainder -= static_cast<float>(count);
        return count;
    }
};

// WiiCompiled PAL Effects::Player::UpdateGasSmokeEffects, 8069BB28–8069BD70.
// These commands precede the original follow/update loops and final helper.
constexpr ExhaustCommands SelectExhaustCommands(const ExhaustInputs& input)
{
    const auto remaining = input.stage == 11 || input.stage == 12 ? 0 : input.countdownRemaining;
    ExhaustCommands result{};
    result.countdownSuppressed = input.countdownGate && remaining > -80;
    result.durationSuppressed = input.suppressionDuration > input.suppressionElapsed;
    result.accelerationPulse = input.accelerateStart && !input.priorAccelerationPulse;

    const bool suppress = input.effectSuppress187 || (input.thunderActive && input.inAction) ||
        (input.stage == 11 && input.nextStage == 12) || input.effectSuppress1940 ||
        input.updatesSinceActivation == 1;
    const bool suppressContinuous = suppress || (input.extraSuppress342 && input.extraSuppress12);
    if (result.accelerationPulse && !result.durationSuppressed && !suppress) {
        result.createPulse = input.allocatedPulse & input.activeSockets & ~input.suppressedPulseSockets;
    } else {
        result.updateContinuous = !result.countdownSuppressed && !result.durationSuppressed &&
            input.emissionControl == 0 && !suppressContinuous;
    }
    if (input.emissionControl == 1 || suppressContinuous)
        result.killContinuous = input.allocatedContinuous & input.activeSockets;
    return result;
}

}
