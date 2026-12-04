#pragma once

#include "banana-flight.h"

#include <cmath>

namespace GreenShell {
struct WallComponents {
    Banana::Vector normal, tangent;
};

// 807DE8B8 splits the incident direction before ObjShell applies reflection.
inline WallComponents SplitWallDirection(Banana::Vector direction, Banana::Vector wall)
{
    const float dot = std::fma(direction.x, wall.x, direction.y * wall.y) + direction.z * wall.z;
    const Banana::Vector normal{wall.x * dot, wall.y * dot, wall.z * dot};
    return {normal, {direction.x - normal.x, direction.y - normal.y, direction.z - normal.z}};
}
}
