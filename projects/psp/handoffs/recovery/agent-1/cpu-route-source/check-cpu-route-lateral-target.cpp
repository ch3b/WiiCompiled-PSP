#include "CpuRouteLateralTarget.hh"
#include "isa/ppc_isa_cr.h"

#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>

using Kinoko::EGG::Vector3f;

namespace {
Vector3f SourceTarget(Vector3f current, Vector3f next, Vector3f up, float turn, float width,
        float lateral, float bias) {
    constexpr float comparisonWord = 0x1.333334p-2f;
    auto forward = next - current;
    forward.normalise2();
    Vector3f normal{forward.y * up.z - forward.z * up.y,
            forward.z * up.x - forward.x * up.z, forward.x * up.y - forward.y * up.x};
    normal.normalise2();

    std::uint32_t cr = 0;
    SetCRFloatResident(cr, 0, std::fabs(turn), comparisonWord);
    cr = PpcCrLogicalResident(cr, 7, 2, 1, 2);
    if (cr & 0x20000000u) {
        const float blend = 1.0f - std::fabs(bias);
        SetCRFloatResident(cr, 0, turn, 0);
        if (!(cr & 0x40000000u)) {
            bias = -bias;
        }
        const float weightedPrevious = lateral * blend;
        const float weightedBias = width * bias;
        lateral = weightedPrevious + weightedBias;
    }
    return {current.x + normal.x * lateral, current.y + normal.y * lateral,
            current.z + normal.z * lateral};
}
} // namespace

int main() {
    constexpr std::array<Vector3f, 3> origins{Vector3f{0, 0, 0}, {-20100, 512, 22000},
            {-20100, 636, 16980}};
    constexpr std::array<Vector3f, 5> routeSteps{Vector3f{0, 0, 0}, {0, 120, -5000},
            {2, 4, 6}, {0, 20, 0}, {2, 3, 1}};
    constexpr std::array<Vector3f, 2> normals{Vector3f{0, 1, 0}, {0, .95f, .12f}};
    const std::array<float, 9> turns{0.0f, 0.3f, -0.3f, std::nextafter(0.3f, 0.0f),
            std::nextafter(-0.3f, 0.0f), -1.0f, 1.0f, INFINITY,
            std::numeric_limits<float>::quiet_NaN()};
    unsigned count = 0;
    for (const auto &origin : origins) {
        for (const auto &step : routeSteps) {
            for (const auto &up : normals) {
                for (float turn : turns) {
                    for (float width : {0.0f, 750.0f, 1100.0f}) {
                        for (float lateral : {0.0f, -25.0f, 100.0f, -935.0f}) {
                            for (float bias : {-1.0f, -.85f, -.05f, 0.0f, .1f, .5f, 1.0f}) {
                                const Vector3f next = origin + step;
                                const auto actual = Kinoko::System::CpuRouteLateralTarget(
                                        origin, next, up, turn, width, lateral, bias);
                                const auto expected = SourceTarget(origin, next, up, turn, width, lateral, bias);
                                assert(actual.x == expected.x && actual.y == expected.y &&
                                        actual.z == expected.z);
                                ++count;
                            }
                        }
                    }
                }
            }
        }
    }
    std::printf("%u exact source lateral target comparisons over the threshold, degenerate and banked vectors passed\n", count);
}
