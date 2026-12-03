#pragma once

#include "red-shell-steering.h"

#include <limits>

namespace RedShell {
inline constexpr uint32_t RouteFloorMask = 0x20e80fff;
inline constexpr uint32_t RouteWallMask = 0xd010f000;

[[nodiscard]] inline uint32_t RouteContactMask(bool airMode)
{
    return airMode ? 0x6cebdbff : 0x6cebdfff;
}

struct RouteContact {
    Banana::Vector push{}, floorNormal{};
    uint32_t surfaces = 0;
    bool hit = false;
    Banana::Vector wallNormal{};
    Banana::Vector minimum{}, maximum{};
    float floorDepth = -std::numeric_limits<float>::min();
    float wallDepth = -std::numeric_limits<float>::min();
    float perpendicularity = 0.f;
};

struct RouteCollisionMotion {
    Banana::Vector position, previous, velocity, up;
    bool airMode, breakOnWall, effectActive, specialSurface;
    unsigned action;
};

// 807B4F00 follows shared KCL collision, floor-attribute and actor effect hooks.
inline float RouteVerticalVelocity(float velocity, bool specialSurface)
{
    if (velocity > 0.f) {
        velocity -= 4.2f;
        if (specialSurface) velocity *= velocity > 100.f ? .125f : .9f;
    } else {
        velocity -= 2.f;
        if (specialSurface && velocity < -100.f) velocity = -100.f;
    }
    return velocity;
}

template <class FloorEntry, class SurfaceUpdate, class BreakItem, class RoadEffect>
void ResolveRouteContact(const RouteContact& contact, RouteCollisionMotion& shell, FloorEntry floorEntry,
                         SurfaceUpdate surfaceUpdate, BreakItem breakItem, RoadEffect roadEffect)
{
    if (contact.hit) {
        if (!shell.airMode) shell.position = shell.position + contact.push;
        else if (contact.push.y > 0.f) shell.position.y += contact.push.y;
        if ((contact.surfaces & RouteFloorMask) && floorEntry(RouteFloorMask)) {
            shell.up = contact.floorNormal;
            const auto normal = shell.up * SteeringDot(shell.velocity, shell.up);
            shell.velocity = {shell.velocity.x - normal.x, shell.velocity.y - normal.y,
                              shell.velocity.z - normal.z};
            surfaceUpdate();
        }
        if ((contact.surfaces & RouteWallMask) && shell.breakOnWall) {
            breakItem();
            return;
        }
        if ((contact.surfaces & 0x20000) && shell.action != 5) {
            roadEffect();
            return;
        }
        if (contact.surfaces & 0x10000) shell.effectActive = true;
    }
    shell.velocity.y = RouteVerticalVelocity(shell.velocity.y, shell.specialSurface);
    shell.velocity.x = shell.position.x - shell.previous.x;
    shell.velocity.z = shell.position.z - shell.previous.z;
}
}
