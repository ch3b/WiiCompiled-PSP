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
