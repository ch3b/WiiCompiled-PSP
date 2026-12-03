#pragma once

#include "game/kart/Status.hh"
#include "game/system/KPadController.hh"

namespace Kinoko::System {

struct CpuDriveChecks {
    float driftSteering;
    float driveSteering;
    float driveSteeringLimit;
    bool startDrift;
    bool endDrift;
    bool keepThrottleAtDriftEnd;
    u8 driftSteeringOption;
    u8 driveSteeringOption;
};

struct CpuDriveStatus {
    bool manualDrift;
    bool hop;
    bool automaticDrift;
    bool steeringStatus61;
};

[[nodiscard]] inline CpuDriveStatus ReadCpuDriveStatus(const Kart::Status &status) {
    using Kart::eStatus;
    return {status.onBit(eStatus::DriftManual), status.onBit(eStatus::Hop),
            status.onBit(eStatus::DriftAuto), status.onBit(eStatus::CpuBodySteering)};
}

struct CpuDriveActionState {
    enum class Phase { Driving, Drifting };
    Phase phase = Phase::Driving;
    float driftSteering = 0.0f;
    float driftSteeringElapsed = 0.0f;
    float driftSteeringRamp = 0.0f;
    float driftEngageAge = 0.0f;
    u8 driftSteeringOption = 0;
    float driveSteering = 0.0f;
    float driveSteeringLimit = 0.0f;
    u8 driveSteeringOption = 0;
};

struct CpuManualDriveSteering {
    float movementLean;
    float actionSteering;
    float originalSteering;
};

// 80730DB4 keeps the action's value before the final movement clamp.
[[nodiscard]] inline CpuManualDriveSteering ReadCpuManualDriveSteering(
        const CpuDriveActionState &state) {
    constexpr float Left = -1.0f;
    constexpr float Right = 1.0f;
    float steering = state.driveSteering < Left ? Left : state.driveSteering;
    if (state.driveSteeringOption != 0) {
        steering = state.driveSteeringLimit < 0.0f ? Right : Left;
    }
    const float movementLean = steering > Right ? Right : steering;
    return {movementLean, steering, state.driveSteering};
}

struct CpuManualDriftSteering {
    float horizontal;
    float auxiliary;
};

// 80730E9C writes the horizontal steering, then a separate auxiliary
// value whose two active windows are measured in source ticks.
[[nodiscard]] inline CpuManualDriftSteering UpdateCpuManualDriftSteering(
        CpuDriveActionState &state, bool grounded, bool hopping) {
    constexpr float RampStep = 0.05f;
    constexpr float MaxElapsed = 9999.9f;
    const float horizontal = grounded && !hopping ?
            state.driftSteering * state.driftSteeringRamp : -state.driftSteering;
    if (state.driftSteeringOption != 0) state.driftSteeringElapsed = 0.0f;
    const float elapsed = state.driftSteeringElapsed;
    const bool auxiliaryActive = (elapsed >= 8.0f && elapsed < 38.0f) || elapsed >= 48.0f;
    const float ramp = state.driftSteeringRamp + RampStep;
    state.driftSteeringRamp = ramp > 1.0f ? 1.0f : ramp;
    const float nextElapsed = elapsed + 1.0f;
    state.driftSteeringElapsed = nextElapsed > MaxElapsed ? MaxElapsed : nextElapsed;
    return {horizontal, auxiliaryActive ? horizontal : 0.0f};
}

struct CpuDriveSteeringFlags {
    bool primary;
    bool kartStatus61;
    bool automatic;
};

// Source 80730BD8 and 807317E8. The two in-tick steering hooks correspond
// to vtable slots +20 and +24 and run before the associated button writes.
template<class DriveSteering, class DriftSteering>
[[nodiscard]] CpuDriveSteeringFlags UpdateCpuDriveAction(CpuDriveActionState &state, u16 &buttons,
        bool automatic, const CpuDriveChecks &checks, const CpuDriveStatus &status,
        DriveSteering driveSteering, DriftSteering driftSteering) {
    constexpr u16 Accelerate = 1;
    constexpr u16 Brake = 2;
    constexpr u16 Drift = 8;
    constexpr float MaxDriftEngageAge = 10.0f;
    const CpuDriveSteeringFlags steering{automatic ||
            state.phase != CpuDriveActionState::Phase::Driving,
            !automatic && status.steeringStatus61, automatic};

    switch (state.phase) {
    case CpuDriveActionState::Phase::Driving:
        state.driveSteeringOption = checks.driveSteeringOption;
        state.driveSteering = checks.driveSteering;
        state.driveSteeringLimit = checks.driveSteeringLimit;
        driveSteering(state);
        buttons |= Accelerate;
        if (!automatic && checks.startDrift) {
            state.driftSteering = checks.driftSteering;
            state.driftEngageAge = 0.0f;
            state.driftSteeringElapsed = 0.0f;
            state.driftSteeringRamp = 0.0f;
            state.phase = CpuDriveActionState::Phase::Drifting;
        }
        break;

    case CpuDriveActionState::Phase::Drifting:
        state.driftSteeringOption = checks.driftSteeringOption;
        driftSteering(state);
        buttons |= automatic ? Accelerate : Accelerate | Drift;
        if (automatic ? status.automaticDrift : (status.manualDrift || status.hop)) {
            if (checks.endDrift) {
                if (!automatic && !checks.keepThrottleAtDriftEnd) {
                    buttons = (buttons & ~(Accelerate | Drift)) | Brake;
                }
                state.phase = CpuDriveActionState::Phase::Driving;
            }
            state.driftEngageAge = 0.0f;
        } else if (state.driftEngageAge > MaxDriftEngageAge) {
            state.phase = CpuDriveActionState::Phase::Driving;
        } else {
            state.driftEngageAge += 1.0f;
        }
        break;
    }

    return steering;
}

} // namespace Kinoko::System
