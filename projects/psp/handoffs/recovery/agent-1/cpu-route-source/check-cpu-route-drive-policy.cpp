#include "CpuRouteDrivePolicy.hh"

#include <array>
#include <cassert>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace Kinoko;
using namespace Kinoko::System;

static void verify(unsigned flags, float speed, float distance) {
    // The two selector values cover reverse steering and existing record flags.
    CpuRouteDriveRecord result{{-1, -1, -1}, 2, 3, 2.5f,
            {0.25f, 0.625f, 0.5f, bool(flags & 128), bool(flags & 128),
             bool(flags & 128), 3, 7}};
    const auto initial = result;
    const auto bit = [flags](unsigned n) { return (flags & (1u << n)) != 0; };
    const CpuRouteDriveInput input{{4, 5, 6}, bit(0), speed, 60, distance,
            bit(6) ? 0.25f : -0.25f, bit(3), -0.525f};
    unsigned calls = 0;
    UpdateCpuRouteDriveRecord(result, input,
            [&] { calls = calls * 10 + 1; return bit(1); },
            [&](bool enabled) { calls = calls * 10 + (enabled ? 2 : 3); return bit(2); },
            [&] { calls = calls * 10 + 4; return bit(4); },
            [&] { calls = calls * 10 + 5; return bit(5); });
    unsigned sourceCalls = 0;
    bool sourceStart = initial.checks.startDrift, sourceEnd = initial.checks.endDrift,
         sourceKeep = initial.checks.keepThrottleAtDriftEnd;
    float sourceDirection = initial.checks.driftSteering, sourceSteering = initial.checks.driveSteering;
    unsigned sourceOption = initial.checks.driftSteeringOption;
    if (!input.currentlyDriving) goto decline;
    sourceCalls = 1;
    if (!bit(1)) goto decline;
    if (!(speed > 33.0f)) goto decline;
    if (!(distance < 5000.0f)) goto decline;
    sourceCalls = 12;
    if (!bit(2)) goto point;
    sourceStart = true;
    sourceDirection = bit(6) ? -1.0f : 1.0f;
    goto point;
decline:
    sourceCalls = sourceCalls * 10 + 3;
point:
    if (!input.hasActivePoint) goto interpolate;
    sourceOption = 1;
    sourceSteering = input.pointDriveSteering * 1.5f;
    sourceCalls = sourceCalls * 10 + 4;
    if (!bit(4)) goto interpolate;
    sourceEnd = true;
    sourceCalls = sourceCalls * 10 + 5;
    if (bit(5)) sourceKeep = true;
interpolate:
    sourceSteering = sourceSteering + 0.01f * (0.0f - sourceSteering);
    const auto& checks = result.checks;
    if (calls != sourceCalls || result.target != input.target ||
            result.steeringWeight != initial.scale * 0.04f || result.headingWeight != initial.scale * 0.05f ||
            checks.startDrift != sourceStart || checks.endDrift != sourceEnd ||
            checks.keepThrottleAtDriftEnd != sourceKeep || checks.driftSteering != sourceDirection ||
            checks.driftSteeringOption != sourceOption ||
            checks.driveSteeringLimit != initial.checks.driveSteeringLimit ||
            checks.driveSteeringOption != initial.checks.driveSteeringOption ||
            std::bit_cast<u32>(checks.driveSteering) != std::bit_cast<u32>(sourceSteering)) std::abort();
}

static unsigned verifyGrandPrix() {
    const std::array<u8, 6> settings{0, 1, 2, 3, 4, 255};
    const std::array turns{-0.8f, -0.3f, -0.25f, 0.0f, 0.25f, 0.3f, 0.8f};
    unsigned cases = 0;
    for (const auto current : settings) {
        for (const auto next : settings) {
            for (const auto before : turns) {
                for (const auto after : turns) {
                    for (bool active : {false, true}) {
                        CpuRouteProgress route{};
                        route.activePoint = active;
                        route.currentProfile = {4, current, 0, before};
                        route.nextProfile = {3, next, 0, after};
                        route.currentTurn = -after;
                        route.distance = 250.0f;
                        const bool begin = next != 1 && next != 2 && (next == 3 || -after == 0.3f);
                        const bool ending = active && current != 3 &&
                                (current == 1 || current == 2 || std::fabs(after) >= 0.3f || before * after < 0);
                        assert(CpuGrandPrixMayApproachDrift(route) == begin);
                        assert(CpuGrandPrixShouldReleaseDrift(route) == ending);
                        CpuRouteDriveRecord record{};
                        UpdateCpuGrandPrixDriveRecord(record, route, true, 69.0f, 70.0f, 0.4f,
                                [&](bool armed) { assert(armed == begin); return armed; });
                        assert(record.checks.startDrift == begin);
                        assert(record.checks.endDrift == ending);
                        assert(record.checks.keepThrottleAtDriftEnd == (ending && current != 2));
                        if (begin) assert(record.checks.driftSteering == -1.0f);
                        if (active) assert(record.checks.driftSteeringOption == 1);
                        ++cases;
                    }
                }
            }
        }
    }
    return cases;
}

int main() {
    unsigned cases = 0;
    for (unsigned bits = 0; bits < 256; ++bits) {
        for (const float speed : {32.0f, 33.0f, 34.0f, NAN}) {
            for (const float distance : {4999.0f, 5000.0f, 5001.0f, NAN}) {
                verify(bits, speed, distance);
                ++cases;
            }
        }
    }
    std::printf("%u route-record checks matched the source gates, preserved fields, steering interpolation and callback order\n", cases);
    std::printf("%u GP route-record checks matched the authored point flag dispatcher\n", verifyGrandPrix());
}
