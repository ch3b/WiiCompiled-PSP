#pragma once

#include "egg/math/Matrix.hh"

#include <array>
#include <cstdint>

namespace RaceFx {

struct ExhaustSocketGroup {
    std::int32_t selector;
    Kinoko::EGG::Vector3f position;
    float pitchDegrees;
    float yawDegrees;
};

struct ExhaustSocket {
    Kinoko::EGG::Vector3f position;
    Kinoko::EGG::Matrix34f emitterMatrix;
};

// WiiCompiled PAL Effects::Player socket update, 806A0B4C. Only the emitter
// basis receives cached scale. Outlet projection uses the unscaled pose
// unless the effect actor requests live Kart::Link scale for position.
// Keep the published position when the selector hides the emitter matrix.
inline std::array<ExhaustSocket, 4> ProjectExhaustSockets(
    const std::array<ExhaustSocketGroup, 2>& groups, const Kinoko::EGG::Matrix34f& pose,
    const Kinoko::EGG::Vector3f& cachedScale, const Kinoko::EGG::Vector3f* livePositionScale)
{
    using Kinoko::EGG::Matrix34f;
    using Kinoko::EGG::Vector3f;
    constexpr float degreesToRadians = 0x1.1df46ap-6f;
    constexpr Vector3f hiddenPosition(0.0f, -10000.0f, 0.0f);

    Matrix34f emitterBasis = pose;
    Matrix34f positionBasis = pose;
    for (unsigned row = 0; row < 3; ++row) {
        emitterBasis.mulRow33(row, cachedScale);
        if (livePositionScale)
            positionBasis.mulRow33(row, *livePositionScale);
    }

    std::array<ExhaustSocket, 4> sockets;
    for (unsigned i = 0; i < groups.size(); ++i) {
        const auto& group = groups[i];
        const float pitch = group.pitchDegrees * degreesToRadians;
        const float yaw = group.yawDegrees * degreesToRadians;
        for (unsigned mirror = 0; mirror < 2; ++mirror) {
            Vector3f position = group.position;
            if (mirror)
                position.x *= -1.0f;

            Matrix34f rotation;
            rotation.makeR({pitch, mirror ? -yaw : yaw, 0.0f});
            auto& socket = sockets[i * 2 + mirror];
            socket.position = positionBasis.ps_multVector(position);
            socket.emitterMatrix = emitterBasis.multiplyTo(rotation);
            const bool hidden = group.selector == -1 || group.selector == (mirror ? 1 : 2);
            socket.emitterMatrix.setBase(3, hidden ? hiddenPosition : socket.position);
        }
    }
    return sockets;
}

}
