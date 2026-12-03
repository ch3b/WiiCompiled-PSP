#pragma once

#include "banana-flight.h"

#include <cstdint>

namespace RedShell {
struct RouteSample {
    uint8_t from, to;
    Banana::Vector position;
};

struct HomingLaunch {
    int setupTicks;
    float setupRate;
    RouteSample route;
    bool acquired;
};

// 807B4878 first launches the shell, then copies the last tracked owner route
// and asks the route solver to bind the target using that starting sample.
template <typename InitializeStraight, typename BindRoute>
HomingLaunch StartHoming(float speed, int setupTicks, unsigned target, RouteSample ownerRoute,
                         bool countBounces, InitializeStraight initializeStraight, BindRoute bindRoute)
{
    initializeStraight(speed, countBounces ? 0 : -1);
    HomingLaunch launch{setupTicks, 1.f / float(setupTicks), ownerRoute, false};
    bindRoute(launch.route, target);
    return launch;
}
}
