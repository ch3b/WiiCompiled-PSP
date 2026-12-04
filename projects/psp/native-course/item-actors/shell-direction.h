#pragma once

#include "green-shell-sticky-direction.h"

#include <egg/math/Quat.hh>

#include <array>

namespace KartItem {

// The mode-zero launch helpers read the Item::PlayerObj movement sample,
// basis, stick contribution and KartMove up vector.
inline Banana::LaunchDirection ResolveShellDirection(const Banana::LaunchOwner& owner,
    const Banana::DirectionOwner& state, Banana::Vector kartMoveUp, bool stickyRoad, bool forward,
    float speed, float multiplier, float cap)
{
    auto launch = Banana::ResolveLaunchAxis(owner, state, forward, speed, multiplier, cap);
    launch.direction = stickyRoad ?
        GreenShell::ShapeStickyDirection(launch.direction, owner.up, kartMoveUp, owner.forward) :
        Banana::ShapeDirection(launch.direction, owner.up, state.directionY);
    return launch;
}

// 807B9DD4 transposes the three basis vectors into the matrix consumed by
// the source PS quaternion conversion at 8019AF48.
inline Kinoko::EGG::Quatf ShellBasisQuaternion(Banana::Vector lateral, Banana::Vector up,
                                              Banana::Vector forward)
{
    const float matrix[3][3]{
        {lateral.x, up.x, forward.x},
        {lateral.y, up.y, forward.y},
        {lateral.z, up.z, forward.z},
    };
    const float trace = (matrix[0][0] + matrix[1][1]) + matrix[2][2];
    if (trace > 0.f) {
        const float root = Kinoko::EGG::Mathf::sqrt(1.f + trace);
        const float scale = .5f / root;
        return {root * .5f, scale * (matrix[2][1] - matrix[1][2]),
                scale * (matrix[0][2] - matrix[2][0]), scale * (matrix[1][0] - matrix[0][1])};
    }

    unsigned axis = matrix[1][1] > matrix[0][0] ? 1 : 0;
    if (matrix[2][2] > matrix[axis][axis]) axis = 2;
    const unsigned second = (axis + 1) % 3;
    const unsigned third = (second + 1) % 3;
    const float root = Kinoko::EGG::Mathf::sqrt(1.f + (matrix[axis][axis] -
                                                  (matrix[second][second] + matrix[third][third])));
    const float scale = root != 0.f ? .5f / root : 0.f;
    std::array<float, 3> vector{};
    vector[axis] = .5f * root;
    vector[second] = scale * (matrix[axis][second] + matrix[second][axis]);
    vector[third] = scale * (matrix[third][axis] + matrix[axis][third]);
    return {scale * (matrix[third][second] - matrix[second][third]),
            vector[0], vector[1], vector[2]};
}

// 807915A8 reads Y and W from inverse(ownerBasis) * itemOrientation.
inline float ShellModelYaw(const Kinoko::EGG::Quatf& ownerBasis,
                           const Kinoko::EGG::Quatf& itemOrientation)
{
    const float normSquared = ownerBasis.squaredNorm();
    float reciprocal = 1.f;
    if (normSquared != 0.f) {
        reciprocal = 1.f / normSquared;
        reciprocal *= std::fma(-normSquared, reciprocal, 2.f);
    }
    const auto relative = (ownerBasis.conjugate() * reciprocal) * itemOrientation;
    const float index = Kinoko::EGG::Mathf::Atan2FIdx(relative.v.y, relative.w);
    return (index * .02454369328916073f) * 2.f;
}

}
