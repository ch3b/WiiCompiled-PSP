#include "CpuSteeringAction.hh"

#include <array>
#include <cmath>
#include <cstdio>

using Kinoko::EGG::Vector3f;
using Kinoko::System::CpuSteeringFromTarget;

int main() {
    constexpr Vector3f up(0.0f, 1.0f, 0.0f);
    constexpr Vector3f forward(0.0f, 0.0f, 1.0f);
    if (CpuSteeringFromTarget(forward, forward, up, 1.0f) != 0.0f) return 1;
    if (CpuSteeringFromTarget(forward, {1, 0, 0}, up, 1.0f) != -1.0f) return 2;
    if (CpuSteeringFromTarget(forward, {-1, 0, 0}, up, 1.0f) != 1.0f) return 3;
    if (CpuSteeringFromTarget(forward, {0, 0, -1}, up, 1.0f) != -1.0f) return 4;

    unsigned cases = 0;
    double maxError = 0.0;
    const std::array<float, 4> gains{0.0f, 0.24f, 0.8f, 2.0f};
    for (int tilt = -6; tilt <= 6; ++tilt) {
        // Rotate a plane with a heading in +Z, then supply an unnormalized normal.
        const double bank = 0.11 * tilt;
        const double sinBank = std::sin(bank), cosBank = std::cos(bank);
        const Vector3f normal{float(sinBank * 2.5), float(cosBank * 2.5), 0.0f};
        for (int step = -110; step <= 110; ++step) {
            const double heading = step * 0.027;
            const double sinHeading = std::sin(heading), cosHeading = std::cos(heading);
            for (float gain : gains) {
                const Vector3f target{float(cosBank * sinHeading * 14 + sinBank * 4),
                        float(-sinBank * sinHeading * 14 + cosBank * 4), float(cosHeading * 14)};
                const double expected = std::clamp(-heading * gain, -1.0, 1.0);
                const double got = CpuSteeringFromTarget(forward * 3.0f, target, normal, gain);
                const double error = std::abs(got - expected);
                if (error > 0.0003) return 5;
                maxError = std::max(maxError, error);
                ++cases;
            }
        }
    }
    std::printf("%u steering cases passed across sloped, scaled and clamped inputs; maximum ideal-angle error %.8g\n",
            cases + 4, maxError);
}
