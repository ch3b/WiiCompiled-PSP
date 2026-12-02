#include "CpuRouteLateralTarget.hh"
#include "isa/ppc_isa_cr.h"

#include <array>
#include <cassert>
#include <cstdio>
#include <limits>

using Kinoko::EGG::Vector3f;
using Kinoko::System::CpuRouteCornerTurn;

static float SourceAngle(const Vector3f &before, const Vector3f &point, const Vector3f &after,
        const Vector3f &up) {
    auto first = point - before;
    auto second = after - point;
    const Vector3f left{up.y * first.z - up.z * first.y,
            up.z * first.x - up.x * first.z, up.x * first.y - up.y * first.x};
    std::uint32_t cr = 0;
    SetCRFloatResident(cr, 0, (first.x * first.x + 0.0f) + first.z * first.z, 0x1p-23f);
    cr = PpcCrLogicalResident(cr, 7, 2, 0, 2);
    if (!(cr & 0x20000000u)) {
        first.normalise2();
    }
    second.normalise2();

    float value = (first.x * second.x + first.y * second.y) + first.z * second.z;
    SetCRFloatResident(cr, 0, value, 1.0f);
    if (cr & 0x40000000u) {
        value = 1.0f;
    } else {
        SetCRFloatResident(cr, 0, value, -1.0f);
        if (cr & 0x80000000u) {
            value = -1.0f;
        }
    }
    const float angle = static_cast<float>(std::acos(static_cast<double>(value)));
    SetCRFloatResident(cr, 0, (left.x * second.x + left.y * second.y) + left.z * second.z, 0.0f);
    return cr & 0x40000000u ? -angle : angle;
}

int main() {
    constexpr std::array<Vector3f, 3> centers{Vector3f{0, 0, 0}, {-20100, 512, 22000},
            {-20100, 636, 16980}};
    constexpr std::array<Vector3f, 3> upVectors{Vector3f{0, 1, 0}, {0, .99f, -.2f}, {0, 0, 0}};
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const std::array<Vector3f, 11> legs{Vector3f{0, 0, 0}, {0, 200, 0},
            {100, 0, 0}, {0, 0, 100}, {-100, 0, 0}, {0, 0, -100}, {0x1p-20f, 1, 0},
            {0x1p-10f, 1, 0}, {-2500, -120, -2900}, {650, 65, -3900}, {nan, 0, 0}};

    unsigned count = 0;
    for (const auto &point : centers) {
        for (const auto &up : upVectors) {
            for (const auto &incoming : legs) {
                for (const auto &outgoing : legs) {
                    const auto before = point - incoming;
                    const auto after = point + outgoing;
                    const float native = CpuRouteCornerTurn(before, point, after, up);
                    const float source = SourceAngle(before, point, after, up);
                    assert(native == source || (std::isnan(native) && std::isnan(source)));
                    ++count;
                }
            }
        }
    }
    std::printf("%u exact comparisons cover the signed course-corner angle and its XZ epsilon gate\n", count);
}
