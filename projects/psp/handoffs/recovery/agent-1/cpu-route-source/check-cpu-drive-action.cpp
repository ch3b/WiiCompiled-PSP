#include "CpuDriveAction.hh"

#include <array>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <limits>

using namespace Kinoko;
using namespace Kinoko::System;

static void check(unsigned selector, unsigned packed, float counter) {
    constexpr CpuDriveActionState::Phase driving = CpuDriveActionState::Phase::Driving;
    constexpr CpuDriveActionState::Phase drifting = CpuDriveActionState::Phase::Drifting;
    const bool automatic = selector & 1;
    const unsigned oldPhase = selector >> 1;
    const CpuDriveChecks checks{0.625f, -0.5f, 0.25f, bool(packed & 1), bool(packed & 2),
            bool(packed & 4), 7, 3};
    Kart::Status kartStatus;
    if (packed & 8) kartStatus.setBit(static_cast<Kart::eStatus>(3));
    if (packed & 16) kartStatus.setBit(static_cast<Kart::eStatus>(19));
    if (packed & 32) kartStatus.setBit(static_cast<Kart::eStatus>(28));
    if (packed & 64) kartStatus.setBit(static_cast<Kart::eStatus>(61));
    const auto status = ReadCpuDriveStatus(kartStatus);
    if (status.manualDrift != bool(packed & 8) || status.hop != bool(packed & 16) ||
            status.automaticDrift != bool(packed & 32) || status.steeringStatus61 != bool(packed & 64)) {
        std::abort();
    }
    CpuDriveActionState action{static_cast<CpuDriveActionState::Phase>(oldPhase), 0.25f, 6.0f, counter, 5,
            0.5f, 1.0f, 2};
    u16 packet = (packed >> 7) & 15;
    const u16 initial = packet;
    unsigned called = 0;
    const auto steer = UpdateCpuDriveAction(action, packet, automatic, checks, status,
            [&](CpuDriveActionState& state) {
                if (packet != initial || state.driveSteering != -0.5f ||
                    state.driveSteeringLimit != 0.25f || state.driveSteeringOption != 3) std::abort();
                called = 20;
            }, [&](CpuDriveActionState& state) {
                if (packet != initial || state.driftSteeringOption != 7) std::abort();
                called = 24;
                // Can be modified by the in-order drift steering callback.
                if (packed & 256) state.driftEngageAge += 1.0f;
            });

    unsigned sourcePhase = oldPhase;
    unsigned sourceButtons = initial;
    unsigned sourceCall = 0;
    bool sourcePrimary = true;
    float sourceCounter = counter;
    if (oldPhase == 0) goto drivingPath;
    if (oldPhase == 1) goto driftingPath;
    goto finish;
drivingPath:
    sourceCall = 20;
    sourceButtons |= 1;
    if (automatic) goto finish;
    sourcePrimary = false;
    if (!checks.startDrift) goto finish;
    sourcePhase = 1;
    sourceCounter = 0.0f;
    goto finish;
driftingPath:
    sourceCall = 24;
    if (packed & 256) sourceCounter += 1.0f;
    sourceButtons |= 1;
    if (automatic) goto autoHold;
    sourceButtons |= 8;
    if (status.manualDrift || status.hop) goto endCheck;
    goto waitForDrift;
autoHold:
    if (!status.automaticDrift) goto waitForDrift;
endCheck:
    if (!checks.endDrift) goto resetCounter;
    if (!automatic && !checks.keepThrottleAtDriftEnd) {
        sourceButtons &= ~1;
        sourceButtons &= ~8;
        sourceButtons |= 2;
    }
    sourcePhase = 0;
resetCounter:
    sourceCounter = 0.0f;
    goto finish;
waitForDrift:
    if (sourceCounter > 10.0f) {
        sourcePhase = 0;
    } else {
        sourceCounter += 1.0f;
    }
finish:
    if (sourcePhase != unsigned(action.phase) || sourceButtons != packet || sourceCall != called ||
            sourcePrimary != steer.primary || (!automatic && status.steeringStatus61) != steer.kartStatus61 ||
            automatic != steer.automatic || std::bit_cast<u32>(sourceCounter) != std::bit_cast<u32>(action.driftEngageAge)) {
        std::fprintf(stderr,"transition mismatch selector=%u bits=%u age=%a\n",selector,packed,double(counter));
        std::abort();
    }
    if (oldPhase == 0 && !automatic && checks.startDrift &&
            (action.driftSteering != 0.625f || action.driftSteeringElapsed != 0.0f ||
             action.phase != drifting)) std::abort();
    if (oldPhase == 2 && (action.phase == driving || action.phase == drifting)) std::abort();
}

int main() {
    const std::array<float, 6> ages{0, 9, 10, 11, 12, std::numeric_limits<float>::quiet_NaN()};
    unsigned tested = 0;
    for (unsigned mode = 0; mode < 6; ++mode) {
        for (unsigned bits = 0; bits < 2048; ++bits) {
            for (const float age : ages) {
                check(mode, bits, age);
                ++tested;
            }
        }
    }
    std::printf("%u pedal and drift transitions match the supplied branch order and 10-tick age limit\n", tested);
}
