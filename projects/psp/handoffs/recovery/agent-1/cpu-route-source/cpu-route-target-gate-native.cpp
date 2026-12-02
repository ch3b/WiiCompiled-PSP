#include "CpuRouteTargetGate.hh"

bool KeepRouteTarget(const Kinoko::System::CpuRouteTarget &target,
        const Kinoko::EGG::Vector3f *points, unsigned mode, float distance, float nearDistance,
        const Kinoko::EGG::Vector3f &kartPosition) {
    return Kinoko::System::CpuKeepRouteTarget(target, mode, distance, nearDistance, kartPosition,
            [points](std::uint8_t index) { return points[index]; });
}
