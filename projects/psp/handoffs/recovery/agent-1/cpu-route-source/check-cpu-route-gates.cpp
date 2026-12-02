#include "CpuRouteDrivePolicy.hh"
#include "isa/ppc_isa_cr.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

using namespace Kinoko::System;

static uint32_t sourceCompare(float left, float right) {
    if (left < right) return 0x80000000u;
    if (left > right) return 0x40000000u;
    if (left == right) return 0x20000000u;
    return 0x10000000u;
}

static void check(unsigned bits, float current, float next) {
    const bool m32 = bits & 1, m36 = bits & 2, m40 = bits & 4, active = bits & 8;
    unsigned calls = 0, sourceCalls = 0;
    const auto c32 = [&] { calls = calls * 10 + 1; return m32; };
    const auto c36 = [&] { calls = calls * 10 + 2; return m36; };
    const auto c40 = [&] { calls = calls * 10 + 3; return m40; };
    const auto approach = CpuMayApproachDrift(next, c32, c36, c40);

    constexpr float threshold = std::bit_cast<float>(0x3e99999au);
    bool sourceApproach = false, sourceRelease = false;
    if ((sourceCalls = 1, m32)) goto finishApproach;
    if ((sourceCalls = 12, m36)) goto finishApproach;
    if (std::rotl(sourceCompare(next, threshold), 3) & 1) goto allowApproach;
    if (!(sourceCalls = 123, m40)) goto finishApproach;
allowApproach:
    sourceApproach = true;
finishApproach:
    if (calls != sourceCalls || approach != sourceApproach) std::abort();

    sourceCalls = 0;
    calls = 0;
    const auto release = CpuShouldReleaseDrift(active, current, next, c32, c36, c40);
    const auto turn = std::rotl(sourceCompare(current * next, 0.0f), 1) & 1;
    const auto magnitude = std::rotl(PpcCrLogicalResident(sourceCompare(std::fabs(next), threshold), 7, 2, 1, 2), 3) & 1;
    if (!active) goto finishRelease;
    if ((sourceCalls = 3, m40)) goto finishRelease;
    if (magnitude || turn) goto allowRelease;
    if ((sourceCalls = 31, m32)) goto allowRelease;
    if (!(sourceCalls = 312, m36)) goto finishRelease;
allowRelease:
    sourceRelease = true;
finishRelease:
    if (calls != sourceCalls || release != sourceRelease) std::abort();
}

int main() {
    constexpr auto threshold = std::bit_cast<float>(0x3e99999au);
    const std::array values{-1.0f, -threshold, -0.0f, 0.0f, 0.2f,
            std::nextafter(threshold, 0.0f), threshold, std::nextafter(threshold, 1.0f),
            1.0f, std::numeric_limits<float>::quiet_NaN()};
    unsigned cases = 0;
    for (unsigned bits = 0; bits < 16; ++bits)
        for (const auto current : values)
            for (const auto next : values) {
                check(bits, current, next);
                ++cases;
            }
    std::printf("%u source route approach/release cases matched both gate outcomes and callback order\n", cases);
}
