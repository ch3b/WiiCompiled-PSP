#include "CpuRouteLateralTarget.hh"

Kinoko::EGG::Vector3f RouteLateralTarget(const Kinoko::EGG::Vector3f &current,
        const Kinoko::EGG::Vector3f &next, const Kinoko::EGG::Vector3f &worldUp,
        float turn, float width, float lateral, float turnBias) {
    return Kinoko::System::CpuRouteLateralTarget(current, next, worldUp, turn, width, lateral, turnBias);
}

float RouteCornerTurn(const Kinoko::EGG::Vector3f &previous, const Kinoko::EGG::Vector3f &current,
        const Kinoko::EGG::Vector3f &next, const Kinoko::EGG::Vector3f &worldUp) {
    return Kinoko::System::CpuRouteCornerTurn(previous, current, next, worldUp);
}
