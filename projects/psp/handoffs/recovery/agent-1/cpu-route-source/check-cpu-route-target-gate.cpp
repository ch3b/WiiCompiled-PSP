#include "CpuRouteTargetGate.hh"
#include "isa/ppc_isa_cr.h"

#include <array>
#include <cassert>
#include <cstdio>

using Kinoko::EGG::Vector3f;

namespace {
constexpr float Epsilon = 0x1p-23f;

std::uint32_t FloatCondition(float a, float b) {
    std::uint32_t cr = 0;
    SetCRFloatResident(cr, 0, a, b);
    return cr;
}

bool SourceLessOrEqual(float a, float b) {
    const auto cr = PpcCrLogicalResident(FloatCondition(a, b), 7, 2, 0, 2);
    return ((cr << 3) | (cr >> 29)) & 1;
}

bool SourceTargetPlane(const Vector3f &start, const Vector3f &end, const Vector3f &kart) {
    const auto step = end - start;
    if (SourceLessOrEqual(step.squaredLength(), Epsilon)) {
        return false;
    }
    const auto cr = FloatCondition(step.dot(kart - start), 0.0f);
    return !(((cr << 1) | (cr >> 31)) & 1);
}

bool SourceKeepsTarget(const Vector3f &target, const std::array<Vector3f, 3> &points,
        unsigned mode, float distance, float threshold, const Vector3f &kart) {
    if (FloatCondition(distance, threshold) & 0x80000000) {
        return true;
    }
    auto direction = points[0] - points[1];
    auto forward = points[1] - points[2];
    direction.normalise2();
    if (mode == 1) {
        if (!SourceLessOrEqual(forward.squaredLength(), Epsilon)) {
            forward.normalise2();
            const auto sum = direction + forward;
            direction = SourceLessOrEqual(sum.squaredLength(), Epsilon) ? forward : sum;
        }
    } else if (mode != 2) {
        return false;
    }
    return SourceTargetPlane(target, target + direction, kart);
}
} // namespace

int main() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const std::array<Vector3f, 10> positions{Vector3f{0, 0, 0}, {1, 0, 0}, {-1, 0, 0},
            {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0x1p-11f, 0, 0},
            {0x1p-12f, 0, 0}, {nan, 0, 0}};
    const std::array<Vector3f, 3> targets{Vector3f{0, 0, 0}, {20, 30, 40}, {0x1p28f, 0, 0}};
    unsigned cases = 0;
    for (const auto &target : targets) {
        for (const auto &previous : positions) {
            for (const auto &next : positions) {
                const std::array<Vector3f, 3> points{previous, Vector3f{0, 0, 0}, next};
                for (const auto &kartOffset : positions) {
                    const auto kart = target + kartOffset;
                    for (unsigned mode : {0, 1, 2, 3}) {
                        for (float distance : {0.0f, 1.0f, 2.0f, nan}) {
                            std::array<std::uint8_t, 3> reads{};
                            size_t n = 0;
                            const bool got = Kinoko::System::CpuKeepRouteTarget(
                                    {target, 11, 17, 21}, mode, distance, 1.0f, kart,
                                    [&](std::uint8_t index) {
                                        assert(n < reads.size());
                                        reads[n++] = index;
                                        return index == 17 ? points[1] :
                                                (index == 11 ? points[0] : points[2]);
                                    });
                            const std::array<std::uint8_t, 3> expectedReads{17, 11, 21};
                            assert(distance < 1.0f ? n == 0 : n == 3 && reads == expectedReads);
                            assert(got == SourceKeepsTarget(target, points, mode, distance, 1.0f, kart));
                            ++cases;
                        }
                    }
                }
            }
        }
    }
    std::printf("%u source route target cases matched distance, point lookup and directional gates\n", cases);
}
