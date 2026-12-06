#pragma once

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>

namespace BoostEffects {

struct Socket {
    std::array<float, 3> translation;
    std::array<float, 3> rotationDegrees;
};

using Affine = std::array<std::array<float, 4>, 3>;

struct PreparedSocket {
    std::array<float, 3> translation;
    std::array<std::array<float, 3>, 3> rotation;
};

inline PreparedSocket Prepare(const Socket& socket)
{
    // Wii StaticR at 8089D6F0: the single-precision degree conversion.
    constexpr float DegreesToRadians = 0.01745329238474369f;
    const float pitch = socket.rotationDegrees[0] * DegreesToRadians;
    const float yaw = socket.rotationDegrees[1] * DegreesToRadians;
    const float cx = std::cos(pitch), sx = std::sin(pitch);
    const float cy = std::cos(yaw), sy = std::sin(yaw);
    const std::array<std::array<float, 3>, 3> local{{
        {cy, sx * sy, cx * sy}, {0.f, cx, -sx}, {-sy, sx * cy, cx * cy},
    }};
    return {socket.translation, local};
}

// Apply the two stages in 806A0B4C. The socket point is transformed by
// the unscaled placement pose. The orientation uses the adjusted basis.
inline Affine Attach(const PreparedSocket& socket, const Affine& placement, const Affine& basis)
{
    const auto& local = socket.rotation;
    Affine attached{};
    for (unsigned row = 0; row < 3; ++row) {
        for (unsigned col = 0; col < 3; ++col)
            attached[row][col] = basis[row][0] * local[0][col] +
                                 basis[row][1] * local[1][col] +
                                 basis[row][2] * local[2][col];
        attached[row][3] = placement[row][0] * socket.translation[0] +
                           placement[row][1] * socket.translation[1] +
                           placement[row][2] * socket.translation[2] + placement[row][3];
    }
    return attached;
}

inline Affine Attach(const Socket& socket, const Affine& placement, const Affine& basis)
{
    return Attach(Prepare(socket), placement, basis);
}

class SocketBank {
public:
    bool Bind(std::span<const uint8_t> data)
    {
        data_ = {};
        if (data.size() != Header + VehicleCount * VehicleBytes ||
            std::memcmp(data.data(), "KEXH", 4) != 0 ||
            Word(data, 4) != (VehicleCount << 16 | 1))
            return false;
        data_ = data;
        return true;
    }

    std::optional<Socket> Get(unsigned vehicle, unsigned instance) const
    {
        if (data_.empty() || vehicle >= VehicleCount || instance >= 4) return {};
        const unsigned at = Header + vehicle * VehicleBytes + (instance / 2) * GroupBytes;
        const unsigned selector = Word(data_, at);
        const bool mirror = instance % 2 != 0;
        // Effects::Player setup at 8068EE70 enables both for 0 and one side
        // for 1 or 2. Every other selector leaves both slots absent.
        if (selector != 0 && selector != (mirror ? 2u : 1u)) return {};
        const auto scalar = [&](unsigned offset) { return std::bit_cast<float>(Word(data_, at + offset)); };
        const float x = scalar(4), y = scalar(8), z = scalar(12);
        const float pitch = scalar(16), yaw = scalar(20);
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
            !std::isfinite(pitch) || !std::isfinite(yaw)) return {};
        // 806A0B4C mirrors this group's local X and yaw for the second side.
        return Socket{{mirror ? -x : x, y, z}, {pitch, mirror ? -yaw : yaw, 0.f}};
    }

private:
    static constexpr unsigned Header = 8, VehicleCount = 36, GroupBytes = 24, VehicleBytes = 2 * GroupBytes;

    static uint32_t Word(std::span<const uint8_t> data, unsigned at)
    {
        return uint32_t(data[at]) | uint32_t(data[at + 1]) << 8 |
               uint32_t(data[at + 2]) << 16 | uint32_t(data[at + 3]) << 24;
    }

    std::span<const uint8_t> data_;
};

}
