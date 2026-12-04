#pragma once

#include "banana-direction.h"
#include "green-shell-wall.h"

namespace KartItem {

struct ShellWallMotion {
    Banana::Vector position, direction, smoothedDirection, up, lateral;
    uint32_t flags, updateFlags;
    int mode, bounces;
    bool horizontalPush, countBounces, reflectOnWall;
};

enum class ShellWallResult { None, Reflected, Break };

inline void NormalizeShellDirection(Banana::Vector& direction)
{
    using Banana::operator*;
    const float lengthSquared = Banana::LaunchLengthSquared(direction);
    if (lengthSquared > 0.f)
        direction = direction * Kinoko::EGG::Mathf::frsqrt(lengthSquared);
}

inline Banana::Vector ShellDirectionCross(Banana::Vector d, Banana::Vector u)
{
    return {std::fma(d.y, u.z, -(d.z * u.y)),
            -std::fma(d.x, u.z, -(d.z * u.x)),
            -std::fma(d.y, u.x, -(d.x * u.y))};
}

template <class BounceCue>
void ReflectShellDirection(ShellWallMotion& shell, Banana::Vector normal, BounceCue bounceCue)
{
    using Banana::operator+;
    using Banana::operator*;
    const auto incoming = shell.direction;
    const auto wall = GreenShell::SplitWallDirection(incoming, normal);
    shell.direction = wall.tangent;
    if (shell.reflectOnWall) {
        shell.direction = shell.direction + wall.normal * -1.f;
        bounceCue();
    }

    if (shell.direction.y > 0.f && shell.direction.y > -incoming.y)
        shell.direction.y += .7f * (-incoming.y - shell.direction.y);
    NormalizeShellDirection(shell.direction);
    shell.lateral = ShellDirectionCross(shell.direction, shell.up);
    shell.smoothedDirection = shell.direction;
}

// Shared ObjKoura wall response at 807B5CA0. The two byte gates at +461
// and +462 control bounce depletion and reflection independently.
template <class BounceCue>
ShellWallResult ResolveShellWall(ShellWallMotion& shell, Banana::Vector wallNormal,
                                 Banana::Vector push, bool forceExpire, BounceCue bounceCue)
{
    if (shell.mode <= 0) return ShellWallResult::None;
    if (wallNormal.y >= .98f) return ShellWallResult::Break;
    wallNormal.y = 0.f;
    if (shell.horizontalPush) {
        shell.position.x += push.x;
        shell.position.z += push.z;
    }

    const auto incoming = shell.direction;
    const float approach = std::fma(incoming.x, wallNormal.x, incoming.y * wallNormal.y) +
                           incoming.z * wallNormal.z;
    if (!(approach < 0.f)) return ShellWallResult::None;

    ReflectShellDirection(shell, wallNormal, bounceCue);
    shell.flags &= ~0x20000u;
    if (shell.countBounces) {
        shell.updateFlags |= 0x20u;
        --shell.bounces;
    }
    if (forceExpire) shell.bounces = -1;
    return ShellWallResult::Reflected;
}

}
